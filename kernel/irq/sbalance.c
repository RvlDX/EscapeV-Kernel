// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2023-2024 Sultan Alsawaf <sultan@kerneltoast.com>.
 * Adapted for Linux 5.4 (EscapeV-VT).
 */

/**
 * DOC: SBalance description
 *
 * Simple in-kernel IRQ balancer that polls every POLL_MS milliseconds using a
 * deferrable timer (no idle CPU wakeups) and moves movable IRQs from the most
 * interrupt-heavy CPU to the least interrupt-heavy CPUs, scaling counts by
 * each CPU's current capacity. Respects _IRQ_NO_BALANCING (such as EscapeV-VT
 * pinned msm_drm and kgsl_3d0_irq) and managed affinity masks.
 */

#define pr_fmt(fmt) "sbalance: " fmt

#include <linux/cpu.h>
#include <linux/freezer.h>
#include <linux/irq.h>
#include <linux/kthread.h>
#include <linux/list_sort.h>
#include <linux/sched/cputime.h>
#include "../sched/sched.h"
#include "internals.h"

/* Perform IRQ balancing every POLL_MS milliseconds */
#define POLL_MS CONFIG_IRQ_SBALANCE_POLL_MSEC

/* Minimum scaled interrupt delta before migrating IRQs */
#define IRQ_SCALED_THRESH CONFIG_IRQ_SBALANCE_THRESH

struct bal_irq {
	struct list_head node;
	struct list_head move_node;
	struct rcu_head rcu;
	struct irq_desc *desc;
	unsigned int delta_nr;
	unsigned int old_nr;
	int prev_cpu;
};

struct bal_domain {
	struct list_head movable_irqs;
	unsigned long old_total;
	unsigned int intrs;
	int cpu;
};

static LIST_HEAD(bal_irq_list);
static DEFINE_SPINLOCK(bal_irq_lock);
static DEFINE_PER_CPU(struct bal_domain, balance_data);
static DEFINE_PER_CPU(unsigned long, cpu_cap);
static cpumask_t cpu_exclude_mask __read_mostly;

void sbalance_desc_add(struct irq_desc *desc)
{
	struct bal_irq *bi;

	bi = kmalloc(sizeof(*bi), GFP_KERNEL);
	if (WARN_ON(!bi))
		return;

	*bi = (typeof(*bi)){ .desc = desc };
	spin_lock(&bal_irq_lock);
	list_add_tail_rcu(&bi->node, &bal_irq_list);
	spin_unlock(&bal_irq_lock);
}

void sbalance_desc_del(struct irq_desc *desc)
{
	struct bal_irq *bi;

	spin_lock(&bal_irq_lock);
	list_for_each_entry(bi, &bal_irq_list, node) {
		if (bi->desc == desc) {
			list_del_rcu(&bi->node);
			kfree_rcu(bi, rcu);
			break;
		}
	}
	spin_unlock(&bal_irq_lock);
}

static int bal_irq_move_node_cmp(void *priv, struct list_head *lhs_p,
				 struct list_head *rhs_p)
{
	const struct bal_irq *lhs = list_entry(lhs_p, typeof(*lhs), move_node);
	const struct bal_irq *rhs = list_entry(rhs_p, typeof(*rhs), move_node);

	if (rhs->delta_nr > lhs->delta_nr)
		return 1;
	if (rhs->delta_nr < lhs->delta_nr)
		return -1;
	return 0;
}

/* Returns false if this IRQ should be ignored for this balancing run */
static bool update_irq_data(struct bal_irq *bi, int *cpu)
{
	struct irq_desc *desc = bi->desc;
	unsigned int nr;

	*cpu = READ_ONCE(desc->last_cpu);
	if ((unsigned int)*cpu >= nr_cpu_ids)
		return false;

	nr = *per_cpu_ptr(desc->kstat_irqs, *cpu);
	if (nr <= bi->old_nr) {
		bi->old_nr = nr;
		return false;
	}

	bi->delta_nr = nr - bi->old_nr;
	bi->old_nr = nr;
	return true;
}

static bool sbalance_irq_movable(struct irq_desc *desc)
{
	return __irq_can_set_affinity(desc) &&
	       !irq_settings_has_no_balance_set(desc) &&
	       !irqd_affinity_is_managed(&desc->irq_data);
}

static int move_irq_to_cpu(struct bal_irq *bi, int cpu)
{
	struct irq_desc *desc = bi->desc;
	int prev_cpu, ret;

	/* Re-verify movability & affinity under desc->lock */
	raw_spin_lock_irq(&desc->lock);
	if (unlikely(!sbalance_irq_movable(desc))) {
		ret = -EPERM;
		goto out_unlock;
	}

	prev_cpu = cpumask_first(desc->irq_common_data.affinity);
	if (prev_cpu == bi->prev_cpu) {
		ret = irq_set_affinity_locked(&desc->irq_data, cpumask_of(cpu),
					      false);
	} else {
		bi->prev_cpu = prev_cpu;
		ret = -EINVAL;
	}
out_unlock:
	raw_spin_unlock_irq(&desc->lock);

	if (!ret) {
		bi->old_nr = *per_cpu_ptr(desc->kstat_irqs, cpu);
		pr_debug("Moved IRQ%d (CPU%d -> CPU%d)\n",
			 irq_desc_get_irq(desc), prev_cpu, cpu);
	}
	return ret;
}

static unsigned int scale_intrs(unsigned int intrs, int cpu)
{
	unsigned long cap = per_cpu(cpu_cap, cpu);

	if (unlikely(!cap))
		return intrs;

	return (unsigned int)((u64)intrs * SCHED_CAPACITY_SCALE / cap);
}

/* Returns true if IRQ balancing should stop */
static bool find_min_bd(const cpumask_t *mask, unsigned int max_intrs,
			struct bal_domain **min_bd)
{
	unsigned int intrs, min_intrs = UINT_MAX;
	struct bal_domain *bd;
	int cpu;

	for_each_cpu(cpu, mask) {
		bd = per_cpu_ptr(&balance_data, cpu);
		intrs = scale_intrs(bd->intrs, bd->cpu);

		/* Terminate when the formerly-max CPU isn't the max anymore */
		if (intrs > max_intrs)
			return true;

		/* Don't move IRQs onto excluded CPUs (e.g. big cores) */
		if (cpumask_test_cpu(cpu, &cpu_exclude_mask))
			continue;

		if (intrs < min_intrs) {
			min_intrs = intrs;
			*min_bd = bd;
		}
	}

	if (min_intrs == UINT_MAX)
		return true;

	return max_intrs - min_intrs < IRQ_SCALED_THRESH;
}

static void balance_irqs(void)
{
	static cpumask_t cpus;
	struct bal_domain *bd, *max_bd = NULL, *min_bd = NULL;
	unsigned int intrs, max_intrs;
	bool moved_irq = false;
	struct bal_irq *bi;
	int cpu;

	cpus_read_lock();
	rcu_read_lock();

	cpumask_copy(&cpus, cpu_active_mask);
	if (unlikely(cpumask_weight(&cpus) <= 1))
		goto unlock;

	for_each_cpu(cpu, &cpus) {
		unsigned long total = kstat_cpu_irqs_sum(cpu);

		per_cpu(cpu_cap, cpu) = cpu_rq(cpu)->cpu_capacity;

		bd = per_cpu_ptr(&balance_data, cpu);
		bd->intrs = (unsigned int)(total - bd->old_total);
		bd->old_total = total;
	}

	list_for_each_entry_rcu(bi, &bal_irq_list, node) {
		if (!sbalance_irq_movable(bi->desc))
			continue;

		if (!update_irq_data(bi, &cpu))
			continue;

		if (cpu != bi->prev_cpu) {
			bi->prev_cpu = cpu;
			continue;
		}

		bd = per_cpu_ptr(&balance_data, cpu);
		list_add_tail(&bi->move_node, &bd->movable_irqs);
	}

	/* Find the most interrupt-heavy CPU with movable IRQs */
	while (1) {
		max_intrs = 0;
		for_each_cpu(cpu, &cpus) {
			bd = per_cpu_ptr(&balance_data, cpu);
			intrs = scale_intrs(bd->intrs, bd->cpu);
			if (intrs > max_intrs) {
				max_intrs = intrs;
				max_bd = bd;
			}
		}

		if (unlikely(!max_intrs))
			goto unlock;

		if (!list_empty(&max_bd->movable_irqs))
			break;

try_next_heaviest:
		if (cpumask_weight(&cpus) <= 2)
			goto unlock;

		__cpumask_clear_cpu(max_bd->cpu, &cpus);
	}

	if (find_min_bd(&cpus, max_intrs, &min_bd))
		goto unlock;

	list_sort(NULL, &max_bd->movable_irqs, bal_irq_move_node_cmp);

	list_for_each_entry(bi, &max_bd->movable_irqs, move_node) {
		intrs = scale_intrs(min_bd->intrs + bi->delta_nr, min_bd->cpu);
		if (intrs >= max_intrs)
			continue;

		if (move_irq_to_cpu(bi, min_bd->cpu))
			continue;

		moved_irq = true;

		min_bd->intrs += bi->delta_nr;
		max_bd->intrs -= min(bi->delta_nr, max_bd->intrs);
		max_intrs = scale_intrs(max_bd->intrs, max_bd->cpu);

		if (find_min_bd(&cpus, max_intrs, &min_bd))
			break;
	}

	if (!moved_irq)
		goto try_next_heaviest;
unlock:
	rcu_read_unlock();
	cpus_read_unlock();

	for_each_possible_cpu(cpu) {
		bd = per_cpu_ptr(&balance_data, cpu);
		INIT_LIST_HEAD(&bd->movable_irqs);
		bd->intrs = 0;
	}
}

struct process_timer {
	struct timer_list timer;
	struct task_struct *task;
};

static void process_timeout(struct timer_list *t)
{
	struct process_timer *timeout = from_timer(timeout, t, timer);

	wake_up_process(timeout->task);
}

static void sbalance_wait(long poll_jiffies)
{
	struct process_timer timer;

	/*
	 * Deferrable freezable sleep (Linux 5.4 compatible): avoids waking
	 * idle CPUs while still letting the freezer suspend cleanly.
	 */
	set_current_state(TASK_IDLE);
	timer.task = current;
	timer_setup_on_stack(&timer.timer, process_timeout, TIMER_DEFERRABLE);
	timer.timer.expires = jiffies + poll_jiffies;
	add_timer(&timer.timer);
	freezer_do_not_count();
	schedule();
	del_timer_sync(&timer.timer);
	destroy_timer_on_stack(&timer.timer);
	freezer_count();
}

static int __noreturn sbalance_thread(void *data)
{
	long poll_jiffies = msecs_to_jiffies(POLL_MS);
	struct bal_domain *bd;
	int cpu;

	if (cpulist_parse(CONFIG_SBALANCE_EXCLUDE_CPUS, &cpu_exclude_mask))
		cpu_exclude_mask = CPU_MASK_NONE;

	for_each_possible_cpu(cpu) {
		bd = per_cpu_ptr(&balance_data, cpu);
		INIT_LIST_HEAD(&bd->movable_irqs);
		bd->cpu = cpu;
	}

	set_freezable();
	while (1) {
		sbalance_wait(poll_jiffies);
		balance_irqs();
	}
}

static int __init sbalance_init(void)
{
	BUG_ON(IS_ERR(kthread_run(sbalance_thread, NULL, "sbalanced")));
	return 0;
}
late_initcall(sbalance_init);
