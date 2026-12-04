// SPDX-License-Identifier: Dual BSD/GPL
/*
 * TCP BBRv3 congestion control (Linux 5.4 port, registered as "bbr3")
 *
 * Key upgrades over BBRv1 ("bbr") for wireless/cellular + fq_codel links:
 * 1. Explicit per-round loss ceiling (inflight_hi) at >2% packet loss with
 *    0.7x multiplicative backoff + 15% headroom, preventing bufferbloat and
 *    retransmit storms on Wi-Fi / CoDel queues, plus exponential upward
 *    re-probing (probe_up_cnt) when congestion clears.
 * 2. Early STARTUP exit if repeated rounds exceed the 2% loss threshold.
 * 3. Gentle PROBE_RTT (0.5x BDP every 5s instead of 4-packet cliff every 10s),
 *    eliminating periodic 200ms latency/FPS stalls in games and VoIP.
 * 4. Smoother PROBE_BW drain/cruise gains (2.77x startup, 0.35x drain,
 *    0.90x PROBE_BW down instead of harsh 0.75x).
 *
 * Kept off at boot (DEFAULT_CUBIC remains default). Enable on-demand via:
 *   sysctl -w net.ipv4.tcp_congestion_control=bbr3
 */
#include <linux/module.h>
#include <net/tcp.h>
#include <linux/inet_diag.h>
#include <linux/inet.h>
#include <linux/math64.h>
#include <linux/random.h>
#include <linux/win_minmax.h>

#define BW_SCALE 24
#define BW_UNIT (1 << BW_SCALE)

#define BBR_SCALE 8
#define BBR_UNIT (1 << BBR_SCALE)

enum bbr3_mode {
	BBR3_STARTUP,
	BBR3_DRAIN,
	BBR3_PROBE_BW,
	BBR3_PROBE_RTT,
};

struct bbr3 {
	u32	min_rtt_us;
	u32	min_rtt_stamp;
	u32	probe_rtt_done_stamp;
	struct minmax bw;
	u32	rtt_cnt;
	u32	next_rtt_delivered;
	u32	probe_up_acked;
	u64	cycle_mstamp;
	u32	mode:3,
		prev_ca_state:3,
		packet_conservation:1,
		round_start:1,
		idle_restart:1,
		probe_rtt_round_done:1,
		loss_in_round:1,
		loss_round_cnt:4,
		pacing_gain:10,
		full_bw_reached:1,
		full_bw_cnt:2,
		cycle_idx:3,
		has_seen_rtt:1;
	u32	cwnd_gain:10,
		ack_epoch_acked:20,
		extra_acked_win_idx:1,
		unused:1;
	u32	prior_cwnd;
	u32	full_bw;
	u64	ack_epoch_mstamp;
	u16	extra_acked[2];
	u16	extra_acked_win_rtts;
	u16	probe_up_rounds;
	u32	inflight_hi;
	u32	round_delivered_start;
	u32	round_lost_start;
	u32	probe_up_cnt;
};

#define CYCLE_LEN	8

static const int bbr3_bw_rtts = CYCLE_LEN + 2;
static const u32 bbr3_min_rtt_win_sec = 5;
static const u32 bbr3_probe_rtt_mode_ms = 200;
static const int bbr3_min_tso_rate = 1200000;
static const int bbr3_pacing_margin_percent = 1;

/* BBRv3 tuned gains */
static const int bbr3_high_gain  = BBR_UNIT * 277 / 100 + 1;
static const int bbr3_drain_gain = BBR_UNIT * 35 / 100;
static const int bbr3_cwnd_gain  = BBR_UNIT * 2;
static const int bbr3_probe_rtt_cwnd_gain = BBR_UNIT / 2;

static const int bbr3_pacing_gain[] = {
	BBR_UNIT * 5 / 4,	/* probe up */
	BBR_UNIT * 90 / 100,	/* BBRv3 gentle 0.90x drain */
	BBR_UNIT, BBR_UNIT, BBR_UNIT,
	BBR_UNIT, BBR_UNIT, BBR_UNIT
};
static const u32 bbr3_cycle_rand = 7;
static const u32 bbr3_cwnd_min_target = 4;

static const u32 bbr3_full_bw_thresh = BBR_UNIT * 5 / 4;
static const u32 bbr3_full_bw_cnt = 3;

/* BBRv3 explicit loss response parameters */
static const u32 bbr3_loss_thresh = BBR_UNIT * 2 / 100; /* 2% loss threshold */
static const u32 bbr3_beta = BBR_UNIT * 70 / 100;       /* 0.7x backoff */
static const u32 bbr3_headroom = BBR_UNIT * 85 / 100;   /* 15% queue headroom */
static const u32 bbr3_full_loss_cnt = 6;

static const int bbr3_extra_acked_gain = BBR_UNIT;
static const u32 bbr3_extra_acked_win_rtts = 5;
static const u32 bbr3_ack_epoch_acked_reset_thresh = 1U << 20;
static const u32 bbr3_extra_acked_max_us = 100 * 1000;

static void bbr3_check_probe_rtt_done(struct sock *sk);
static void bbr3_reset_probe_bw_mode(struct sock *sk);

static bool bbr3_full_bw_reached(const struct sock *sk)
{
	const struct bbr3 *bbr = inet_csk_ca(sk);

	return bbr->full_bw_reached;
}

static u32 bbr3_max_bw(const struct sock *sk)
{
	struct bbr3 *bbr = inet_csk_ca(sk);

	return minmax_get(&bbr->bw);
}

static u16 bbr3_extra_acked(const struct sock *sk)
{
	struct bbr3 *bbr = inet_csk_ca(sk);

	return max(bbr->extra_acked[0], bbr->extra_acked[1]);
}

static u64 bbr3_rate_bytes_per_sec(struct sock *sk, u64 rate, int gain)
{
	unsigned int mss = tcp_sk(sk)->mss_cache;

	rate *= mss;
	rate *= gain;
	rate >>= BBR_SCALE;
	rate *= USEC_PER_SEC / 100 * (100 - bbr3_pacing_margin_percent);
	return rate >> BW_SCALE;
}

static unsigned long bbr3_bw_to_pacing_rate(struct sock *sk, u32 bw, int gain)
{
	u64 rate = bw;

	rate = bbr3_rate_bytes_per_sec(sk, rate, gain);
	rate = min_t(u64, rate, sk->sk_max_pacing_rate);
	return rate;
}

static void bbr3_init_pacing_rate_from_rtt(struct sock *sk)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);
	u64 bw;
	u32 rtt_us;

	if (tp->srtt_us) {
		rtt_us = max(tp->srtt_us >> 3, 1U);
		bbr->has_seen_rtt = 1;
	} else {
		rtt_us = USEC_PER_MSEC;
	}
	bw = (u64)tp->snd_cwnd * BW_UNIT;
	do_div(bw, rtt_us);
	sk->sk_pacing_rate = bbr3_bw_to_pacing_rate(sk, bw, bbr3_high_gain);
}

static void bbr3_set_pacing_rate(struct sock *sk, u32 bw, int gain)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);
	unsigned long rate = bbr3_bw_to_pacing_rate(sk, bw, gain);

	if (unlikely(!bbr->has_seen_rtt && tp->srtt_us))
		bbr3_init_pacing_rate_from_rtt(sk);
	if (bbr3_full_bw_reached(sk) || rate > sk->sk_pacing_rate)
		sk->sk_pacing_rate = rate;
}

static u32 bbr3_min_tso_segs(struct sock *sk)
{
	return sk->sk_pacing_rate < (bbr3_min_tso_rate >> 3) ? 1 : 2;
}

static u32 bbr3_tso_segs_goal(struct sock *sk)
{
	struct tcp_sock *tp = tcp_sk(sk);
	u32 segs, bytes;

	bytes = min_t(unsigned long,
		      sk->sk_pacing_rate >> READ_ONCE(sk->sk_pacing_shift),
		      GSO_MAX_SIZE - 1 - MAX_TCP_HEADER);
	segs = max_t(u32, bytes / max_t(u32, tp->mss_cache, 1U),
		     bbr3_min_tso_segs(sk));

	return min(segs, 0x7FU);
}

static void bbr3_save_cwnd(struct sock *sk)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);

	if (bbr->prev_ca_state < TCP_CA_Recovery && bbr->mode != BBR3_PROBE_RTT)
		bbr->prior_cwnd = tp->snd_cwnd;
	else
		bbr->prior_cwnd = max(bbr->prior_cwnd, tp->snd_cwnd);
}

static void bbr3_cwnd_event(struct sock *sk, enum tcp_ca_event event)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);

	if (event == CA_EVENT_TX_START && tp->app_limited) {
		bbr->idle_restart = 1;
		bbr->ack_epoch_mstamp = tp->tcp_mstamp;
		bbr->ack_epoch_acked = 0;
		if (bbr->mode == BBR3_PROBE_BW)
			bbr3_set_pacing_rate(sk, bbr3_max_bw(sk), BBR_UNIT);
		else if (bbr->mode == BBR3_PROBE_RTT)
			bbr3_check_probe_rtt_done(sk);
	}
}

static u32 bbr3_bdp(struct sock *sk, u32 bw, int gain)
{
	struct bbr3 *bbr = inet_csk_ca(sk);
	u32 bdp;
	u64 w;

	if (unlikely(bbr->min_rtt_us == ~0U))
		return TCP_INIT_CWND;

	w = (u64)bw * bbr->min_rtt_us;
	bdp = (((w * gain) >> BBR_SCALE) + BW_UNIT - 1) / BW_UNIT;

	return bdp;
}

static u32 bbr3_quantization_budget(struct sock *sk, u32 cwnd)
{
	struct bbr3 *bbr = inet_csk_ca(sk);

	cwnd += 3 * bbr3_tso_segs_goal(sk);
	cwnd = (cwnd + 1) & ~1U;
	if (bbr->mode == BBR3_PROBE_BW && bbr->cycle_idx == 0)
		cwnd += 2;

	return cwnd;
}

static u32 bbr3_inflight(struct sock *sk, u32 bw, int gain)
{
	u32 inflight = bbr3_bdp(sk, bw, gain);

	return bbr3_quantization_budget(sk, inflight);
}

static u32 bbr3_packets_in_net_at_edt(struct sock *sk, u32 inflight_now)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);
	u64 now_ns, edt_ns, interval_us;
	u32 interval_delivered, inflight_at_edt;

	now_ns = tp->tcp_clock_cache;
	edt_ns = max(tp->tcp_wstamp_ns, now_ns);
	interval_us = div_u64(edt_ns - now_ns, NSEC_PER_USEC);
	interval_delivered = (u64)bbr3_max_bw(sk) * interval_us >> BW_SCALE;
	inflight_at_edt = inflight_now;
	if (bbr->pacing_gain > BBR_UNIT)
		inflight_at_edt += bbr3_tso_segs_goal(sk);
	if (interval_delivered >= inflight_at_edt)
		return 0;
	return inflight_at_edt - interval_delivered;
}

static u32 bbr3_ack_aggregation_cwnd(struct sock *sk)
{
	u32 max_aggr_cwnd, aggr_cwnd = 0;

	if (bbr3_extra_acked_gain && bbr3_full_bw_reached(sk)) {
		max_aggr_cwnd = ((u64)bbr3_max_bw(sk) * bbr3_extra_acked_max_us)
				/ BW_UNIT;
		aggr_cwnd = (bbr3_extra_acked_gain * bbr3_extra_acked(sk))
			     >> BBR_SCALE;
		aggr_cwnd = min(aggr_cwnd, max_aggr_cwnd);
	}

	return aggr_cwnd;
}

static u32 bbr3_probe_rtt_cwnd(struct sock *sk)
{
	u32 probe_cwnd = bbr3_bdp(sk, bbr3_max_bw(sk), bbr3_probe_rtt_cwnd_gain);

	return max(bbr3_cwnd_min_target, probe_cwnd);
}

/* Bound cwnd by BBRv3 inflight_hi headroom unless actively probing upward */
static u32 bbr3_bound_cwnd_for_inflight_model(struct sock *sk, u32 target_cwnd)
{
	const struct bbr3 *bbr = inet_csk_ca(sk);
	u32 cap = ~0U;

	if (bbr->mode == BBR3_STARTUP || bbr->inflight_hi == ~0U)
		return target_cwnd;

	if ((bbr->mode == BBR3_PROBE_BW && bbr->cycle_idx != 0) ||
	    bbr->mode == BBR3_PROBE_RTT) {
		cap = max_t(u32,
			    ((u64)bbr->inflight_hi * bbr3_headroom) >> BBR_SCALE,
			    bbr3_cwnd_min_target);
	} else {
		cap = bbr->inflight_hi;
	}

	return min(target_cwnd, cap);
}

static bool bbr3_set_cwnd_to_recover_or_restore(
	struct sock *sk, const struct rate_sample *rs, u32 acked, u32 *new_cwnd)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);
	u8 prev_state = bbr->prev_ca_state, state = inet_csk(sk)->icsk_ca_state;
	u32 cwnd = tp->snd_cwnd;

	if (rs->losses > 0)
		cwnd = max_t(s32, cwnd - rs->losses, 1);

	if (state == TCP_CA_Recovery && prev_state != TCP_CA_Recovery) {
		bbr->packet_conservation = 1;
		bbr->next_rtt_delivered = tp->delivered;
		cwnd = tcp_packets_in_flight(tp) + acked;
	} else if (prev_state >= TCP_CA_Recovery && state < TCP_CA_Recovery) {
		cwnd = max(cwnd, bbr->prior_cwnd);
		bbr->packet_conservation = 0;
	}
	bbr->prev_ca_state = state;

	if (bbr->packet_conservation) {
		*new_cwnd = max(cwnd, tcp_packets_in_flight(tp) + acked);
		return true;
	}
	*new_cwnd = cwnd;
	return false;
}

static void bbr3_set_cwnd(struct sock *sk, const struct rate_sample *rs,
			  u32 acked, u32 bw, int gain)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);
	u32 cwnd = tp->snd_cwnd, target_cwnd = 0;

	if (!acked)
		goto done;

	if (bbr3_set_cwnd_to_recover_or_restore(sk, rs, acked, &cwnd))
		goto done;

	target_cwnd = bbr3_bdp(sk, bw, gain);
	target_cwnd += bbr3_ack_aggregation_cwnd(sk);
	target_cwnd = bbr3_quantization_budget(sk, target_cwnd);
	target_cwnd = bbr3_bound_cwnd_for_inflight_model(sk, target_cwnd);

	if (bbr3_full_bw_reached(sk))
		cwnd = min(cwnd + acked, target_cwnd);
	else if (cwnd < target_cwnd || tp->delivered < TCP_INIT_CWND)
		cwnd = cwnd + acked;

	cwnd = bbr3_bound_cwnd_for_inflight_model(sk, cwnd);
	cwnd = max(cwnd, bbr3_cwnd_min_target);

done:
	tp->snd_cwnd = min(cwnd, tp->snd_cwnd_clamp);
	if (bbr->mode == BBR3_PROBE_RTT)
		tp->snd_cwnd = min(tp->snd_cwnd, bbr3_probe_rtt_cwnd(sk));
}

/* Each round trip in PROBE_BW probe-up, double volume of probing data */
static void bbr3_raise_inflight_hi_slope(struct sock *sk)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);
	u32 growth_this_round, cnt;

	growth_this_round = 1U << bbr->probe_up_rounds;
	bbr->probe_up_rounds = min_t(u16, bbr->probe_up_rounds + 1, 30);
	cnt = max(tp->snd_cwnd, bbr3_cwnd_min_target) / growth_this_round;
	bbr->probe_up_cnt = max(cnt, 1U);
}

static bool bbr3_is_inflight_hi_limited(const struct sock *sk,
					const struct rate_sample *rs)
{
	const struct tcp_sock *tp = tcp_sk(sk);
	const struct bbr3 *bbr = inet_csk_ca(sk);
	u32 max_hi = min(tp->snd_cwnd_clamp, ~0U - 1);

	if (bbr->inflight_hi >= max_hi)
		return false;

	return (tcp_is_cwnd_limited(sk) && tp->snd_cwnd >= bbr->inflight_hi) ||
	       rs->prior_in_flight >= bbr->inflight_hi;
}

/* Update BBRv3 inflight_hi ceiling on >2% round loss & probe up in PROBE_BW */
static bool bbr3_adapt_upper_bounds(struct sock *sk, const struct rate_sample *rs)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);
	u32 max_hi = min(tp->snd_cwnd_clamp, ~0U - 1);
	bool hi_limited = false;

	if (rs->losses > 0)
		bbr->loss_in_round = 1;

	/* Exponential upward probing of inflight_hi during clean probe-up phase */
	if (bbr->inflight_hi != ~0U && !rs->losses) {
		if (rs->prior_in_flight > bbr->inflight_hi)
			bbr->inflight_hi = min(rs->prior_in_flight, max_hi);

		if (bbr->mode == BBR3_PROBE_BW && bbr->cycle_idx == 0 &&
		    bbr3_is_inflight_hi_limited(sk, rs)) {
			u32 cnt = max(bbr->probe_up_cnt, 1U);
			u64 total_acked = (u64)bbr->probe_up_acked +
					  rs->acked_sacked;

			hi_limited = !bbr->loss_in_round;
			if (total_acked >= cnt) {
				u64 delta = div_u64_rem(total_acked, cnt,
							&bbr->probe_up_acked);

				bbr->inflight_hi = min_t(u64,
					(u64)bbr->inflight_hi + delta,
					max_hi);
			} else {
				bbr->probe_up_acked = (u32)total_acked;
			}

			if (bbr->inflight_hi >= max_hi)
				hi_limited = false;

			if (bbr->round_start)
				bbr3_raise_inflight_hi_slope(sk);
		}
	}

	if (!bbr->round_start)
		return hi_limited;

	if (bbr->loss_in_round) {
		u32 delivered = tp->delivered - bbr->round_delivered_start;
		u32 lost = tp->lost - bbr->round_lost_start;

		if (delivered > 0 &&
		    (u64)lost * BBR_UNIT >= (u64)delivered * bbr3_loss_thresh) {
			u32 inflight_now = tcp_packets_in_flight(tp);
			u32 backed_off = max_t(u32,
				((u64)tp->snd_cwnd * bbr3_beta) >> BBR_SCALE,
				bbr3_cwnd_min_target);

			if (bbr->mode == BBR3_STARTUP) {
				if (++bbr->loss_round_cnt >= bbr3_full_loss_cnt) {
					u32 bdp = bbr3_inflight(sk,
								bbr3_max_bw(sk),
								BBR_UNIT);

					bbr->full_bw_reached = 1;
					bbr->inflight_hi = min(max3(inflight_now,
								    backed_off,
								    bdp),
							       max_hi);
					bbr->probe_up_rounds = 0;
					bbr3_raise_inflight_hi_slope(sk);
					bbr->probe_up_acked = 0;
				}
			} else {
				bbr->inflight_hi = min(max(inflight_now,
							   backed_off),
						       max_hi);
				bbr->probe_up_rounds = 0;
				bbr3_raise_inflight_hi_slope(sk);
				bbr->probe_up_acked = 0;
				hi_limited = false;
			}
		} else if (bbr->mode == BBR3_STARTUP) {
			bbr->loss_round_cnt = 0;
		}
	} else if (bbr->mode == BBR3_STARTUP) {
		bbr->loss_round_cnt = 0;
	}

	bbr->loss_in_round = 0;
	bbr->round_delivered_start = tp->delivered;
	bbr->round_lost_start = tp->lost;
	return hi_limited;
}

static bool bbr3_is_next_cycle_phase(struct sock *sk,
				     const struct rate_sample *rs,
				     bool hi_limited)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);
	bool is_full_length =
		tcp_stamp_us_delta(tp->delivered_mstamp, bbr->cycle_mstamp) >
		bbr->min_rtt_us;
	u32 inflight, bw;

	if (bbr->pacing_gain == BBR_UNIT)
		return is_full_length;

	inflight = bbr3_packets_in_net_at_edt(sk, rs->prior_in_flight);
	bw = bbr3_max_bw(sk);

	if (bbr->pacing_gain > BBR_UNIT) {
		if (!rs->losses && !bbr->loss_in_round &&
		    (hi_limited || bbr3_is_inflight_hi_limited(sk, rs)))
			return false;

		return is_full_length &&
			(rs->losses || bbr->loss_in_round ||
			 inflight >= min(bbr3_inflight(sk, bw,
						       bbr->pacing_gain),
					 tp->snd_cwnd_clamp));
	}

	return is_full_length ||
		inflight <= bbr3_inflight(sk, bw, BBR_UNIT);
}

static void bbr3_advance_cycle_phase(struct sock *sk)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);

	bbr->cycle_idx = (bbr->cycle_idx + 1) & (CYCLE_LEN - 1);
	bbr->cycle_mstamp = tp->delivered_mstamp;
	if (bbr->cycle_idx == 0) {
		bbr->next_rtt_delivered = tp->delivered;
		bbr->probe_up_rounds = 0;
		bbr3_raise_inflight_hi_slope(sk);
		bbr->probe_up_acked = 0;
	}
}

static void bbr3_update_cycle_phase(struct sock *sk,
				    const struct rate_sample *rs,
				    bool hi_limited)
{
	struct bbr3 *bbr = inet_csk_ca(sk);

	if (bbr->mode == BBR3_PROBE_BW &&
	    bbr3_is_next_cycle_phase(sk, rs, hi_limited))
		bbr3_advance_cycle_phase(sk);
}

static void bbr3_reset_startup_mode(struct sock *sk)
{
	struct bbr3 *bbr = inet_csk_ca(sk);

	bbr->mode = BBR3_STARTUP;
}

static void bbr3_reset_probe_bw_mode(struct sock *sk)
{
	struct bbr3 *bbr = inet_csk_ca(sk);

	bbr->mode = BBR3_PROBE_BW;
	bbr->cycle_idx = CYCLE_LEN - 1 - prandom_u32_max(bbr3_cycle_rand);
	bbr3_advance_cycle_phase(sk);
}

static void bbr3_reset_mode(struct sock *sk)
{
	if (!bbr3_full_bw_reached(sk))
		bbr3_reset_startup_mode(sk);
	else
		bbr3_reset_probe_bw_mode(sk);
}

static void bbr3_update_bw(struct sock *sk, const struct rate_sample *rs)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);
	u64 bw;

	bbr->round_start = 0;
	if (rs->delivered < 0 || rs->interval_us <= 0)
		return;

	if (!before(rs->prior_delivered, bbr->next_rtt_delivered)) {
		bbr->next_rtt_delivered = tp->delivered;
		bbr->rtt_cnt++;
		bbr->round_start = 1;
		bbr->packet_conservation = 0;
	}

	bw = div64_long((u64)rs->delivered * BW_UNIT, rs->interval_us);
	if (!rs->is_app_limited || bw >= bbr3_max_bw(sk))
		minmax_running_max(&bbr->bw, bbr3_bw_rtts, bbr->rtt_cnt, bw);
}

static void bbr3_update_ack_aggregation(struct sock *sk,
					const struct rate_sample *rs)
{
	u32 epoch_us, expected_acked, extra_acked;
	struct bbr3 *bbr = inet_csk_ca(sk);
	struct tcp_sock *tp = tcp_sk(sk);

	if (!bbr3_extra_acked_gain || rs->acked_sacked <= 0 ||
	    rs->delivered < 0 || rs->interval_us <= 0)
		return;

	if (bbr->round_start) {
		bbr->extra_acked_win_rtts = min_t(u16, 0x1F,
						  bbr->extra_acked_win_rtts + 1);
		if (bbr->extra_acked_win_rtts >= bbr3_extra_acked_win_rtts) {
			bbr->extra_acked_win_rtts = 0;
			bbr->extra_acked_win_idx = bbr->extra_acked_win_idx ? 0 : 1;
			bbr->extra_acked[bbr->extra_acked_win_idx] = 0;
		}
	}

	epoch_us = tcp_stamp_us_delta(tp->delivered_mstamp,
				      bbr->ack_epoch_mstamp);
	expected_acked = ((u64)bbr3_max_bw(sk) * epoch_us) / BW_UNIT;

	if (bbr->ack_epoch_acked <= expected_acked ||
	    (bbr->ack_epoch_acked + rs->acked_sacked >=
	     bbr3_ack_epoch_acked_reset_thresh)) {
		bbr->ack_epoch_acked = 0;
		bbr->ack_epoch_mstamp = tp->delivered_mstamp;
		expected_acked = 0;
	}

	bbr->ack_epoch_acked = min_t(u32, 0xFFFFF,
				     bbr->ack_epoch_acked + rs->acked_sacked);
	extra_acked = bbr->ack_epoch_acked - expected_acked;
	extra_acked = min_t(u32, extra_acked, min_t(u32, tp->snd_cwnd, 0xFFFFU));
	if (extra_acked > bbr->extra_acked[bbr->extra_acked_win_idx])
		bbr->extra_acked[bbr->extra_acked_win_idx] = (u16)extra_acked;
}

static void bbr3_check_full_bw_reached(struct sock *sk,
				       const struct rate_sample *rs)
{
	struct bbr3 *bbr = inet_csk_ca(sk);
	u32 bw_thresh;

	if (bbr3_full_bw_reached(sk) || !bbr->round_start || rs->is_app_limited)
		return;

	bw_thresh = (u64)bbr->full_bw * bbr3_full_bw_thresh >> BBR_SCALE;
	if (bbr3_max_bw(sk) >= bw_thresh) {
		bbr->full_bw = bbr3_max_bw(sk);
		bbr->full_bw_cnt = 0;
		return;
	}
	++bbr->full_bw_cnt;
	bbr->full_bw_reached = bbr->full_bw_cnt >= bbr3_full_bw_cnt;
}

static void bbr3_check_drain(struct sock *sk, const struct rate_sample *rs)
{
	struct bbr3 *bbr = inet_csk_ca(sk);

	if (bbr->mode == BBR3_STARTUP && bbr3_full_bw_reached(sk)) {
		bbr->mode = BBR3_DRAIN;
		tcp_sk(sk)->snd_ssthresh =
				bbr3_inflight(sk, bbr3_max_bw(sk), BBR_UNIT);
	}
	if (bbr->mode == BBR3_DRAIN &&
	    bbr3_packets_in_net_at_edt(sk, tcp_packets_in_flight(tcp_sk(sk))) <=
	    bbr3_inflight(sk, bbr3_max_bw(sk), BBR_UNIT))
		bbr3_reset_probe_bw_mode(sk);
}

static void bbr3_check_probe_rtt_done(struct sock *sk)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);

	if (!(bbr->probe_rtt_done_stamp &&
	      after(tcp_jiffies32, bbr->probe_rtt_done_stamp)))
		return;

	bbr->min_rtt_stamp = tcp_jiffies32;
	tp->snd_cwnd = max(tp->snd_cwnd, bbr->prior_cwnd);
	bbr3_reset_mode(sk);
}

static void bbr3_update_min_rtt(struct sock *sk, const struct rate_sample *rs)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);
	bool filter_expired, allow_expired_replace;

	filter_expired = after(tcp_jiffies32,
			       bbr->min_rtt_stamp + bbr3_min_rtt_win_sec * HZ);
	allow_expired_replace = !bbr3_probe_rtt_mode_ms || bbr->idle_restart ||
				(bbr->mode == BBR3_PROBE_RTT &&
				 bbr->probe_rtt_done_stamp &&
				 (bbr->round_start ||
				  bbr->probe_rtt_round_done));
	if (rs->rtt_us >= 0 &&
	    (rs->rtt_us < bbr->min_rtt_us ||
	     (filter_expired && allow_expired_replace && !rs->is_ack_delayed))) {
		bbr->min_rtt_us = rs->rtt_us;
		bbr->min_rtt_stamp = tcp_jiffies32;
	}

	if (bbr3_probe_rtt_mode_ms > 0 && filter_expired &&
	    !bbr->idle_restart && bbr->mode != BBR3_PROBE_RTT) {
		bbr->mode = BBR3_PROBE_RTT;
		bbr3_save_cwnd(sk);
		bbr->probe_rtt_done_stamp = 0;
	}

	if (bbr->mode == BBR3_PROBE_RTT) {
		tp->app_limited =
			(tp->delivered + tcp_packets_in_flight(tp)) ? : 1;
		if (!bbr->probe_rtt_done_stamp &&
		    tcp_packets_in_flight(tp) <= bbr3_probe_rtt_cwnd(sk)) {
			bbr->probe_rtt_done_stamp = (tcp_jiffies32 +
				msecs_to_jiffies(bbr3_probe_rtt_mode_ms)) ? : 1;
			bbr->probe_rtt_round_done = 0;
			bbr->next_rtt_delivered = tp->delivered;
		} else if (bbr->probe_rtt_done_stamp) {
			if (bbr->round_start)
				bbr->probe_rtt_round_done = 1;
			if (bbr->probe_rtt_round_done)
				bbr3_check_probe_rtt_done(sk);
		}
	}
	if (rs->delivered > 0)
		bbr->idle_restart = 0;
}

static void bbr3_update_gains(struct sock *sk)
{
	struct bbr3 *bbr = inet_csk_ca(sk);

	switch (bbr->mode) {
	case BBR3_STARTUP:
		bbr->pacing_gain = bbr3_high_gain;
		bbr->cwnd_gain	 = bbr3_high_gain;
		break;
	case BBR3_DRAIN:
		bbr->pacing_gain = bbr3_drain_gain;
		bbr->cwnd_gain	 = bbr3_high_gain;
		break;
	case BBR3_PROBE_BW:
		bbr->pacing_gain = bbr3_pacing_gain[bbr->cycle_idx];
		bbr->cwnd_gain	 = bbr3_cwnd_gain;
		if (bbr->cycle_idx == 0)
			bbr->cwnd_gain += BBR_UNIT / 4;
		break;
	case BBR3_PROBE_RTT:
		bbr->pacing_gain = BBR_UNIT;
		bbr->cwnd_gain	 = BBR_UNIT;
		break;
	default:
		WARN_ONCE(1, "BBRv3 bad mode: %u\n", bbr->mode);
		break;
	}
}

static void bbr3_main(struct sock *sk, const struct rate_sample *rs)
{
	struct bbr3 *bbr = inet_csk_ca(sk);
	bool hi_limited;
	u32 bw;

	bbr3_update_bw(sk, rs);
	bbr3_update_ack_aggregation(sk, rs);
	hi_limited = bbr3_adapt_upper_bounds(sk, rs);
	bbr3_update_cycle_phase(sk, rs, hi_limited);
	bbr3_check_full_bw_reached(sk, rs);
	bbr3_check_drain(sk, rs);
	bbr3_update_min_rtt(sk, rs);
	bbr3_update_gains(sk);

	bw = bbr3_max_bw(sk);
	bbr3_set_pacing_rate(sk, bw, bbr->pacing_gain);
	bbr3_set_cwnd(sk, rs, rs->acked_sacked, bw, bbr->cwnd_gain);
}

static void bbr3_init(struct sock *sk)
{
	struct tcp_sock *tp = tcp_sk(sk);
	struct bbr3 *bbr = inet_csk_ca(sk);

	memset(bbr, 0, sizeof(*bbr));
	tp->snd_ssthresh = TCP_INFINITE_SSTHRESH;
	bbr->next_rtt_delivered = tp->delivered;
	bbr->prev_ca_state = TCP_CA_Open;
	bbr->min_rtt_us = tcp_min_rtt(tp);
	bbr->min_rtt_stamp = tcp_jiffies32;

	minmax_reset(&bbr->bw, bbr->rtt_cnt, 0);
	bbr3_init_pacing_rate_from_rtt(sk);
	bbr3_reset_startup_mode(sk);

	bbr->ack_epoch_mstamp = tp->tcp_mstamp;
	bbr->inflight_hi = ~0U;
	bbr->round_delivered_start = tp->delivered;
	bbr->round_lost_start = tp->lost;
	bbr->probe_up_cnt = TCP_INIT_CWND;
	bbr->probe_up_rounds = 1;

	cmpxchg(&sk->sk_pacing_status, SK_PACING_NONE, SK_PACING_NEEDED);
}

static u32 bbr3_sndbuf_expand(struct sock *sk)
{
	return 3;
}

static u32 bbr3_undo_cwnd(struct sock *sk)
{
	struct bbr3 *bbr = inet_csk_ca(sk);

	bbr->full_bw = 0;
	bbr->full_bw_cnt = 0;
	bbr->loss_round_cnt = 0;
	bbr->loss_in_round = 0;
	bbr->inflight_hi = ~0U;
	bbr->probe_up_acked = 0;
	bbr->probe_up_rounds = 0;
	return max(tcp_sk(sk)->snd_cwnd, bbr->prior_cwnd);
}

static u32 bbr3_ssthresh(struct sock *sk)
{
	bbr3_save_cwnd(sk);
	return tcp_sk(sk)->snd_ssthresh;
}

static size_t bbr3_get_info(struct sock *sk, u32 ext, int *attr,
			    union tcp_cc_info *info)
{
	if (ext & (1 << (INET_DIAG_BBRINFO - 1)) ||
	    ext & (1 << (INET_DIAG_VEGASINFO - 1))) {
		struct tcp_sock *tp = tcp_sk(sk);
		struct bbr3 *bbr = inet_csk_ca(sk);
		u64 bw = bbr3_max_bw(sk);

		bw = bw * tp->mss_cache * USEC_PER_SEC >> BW_SCALE;
		memset(&info->bbr, 0, sizeof(info->bbr));
		info->bbr.bbr_bw_lo		= (u32)bw;
		info->bbr.bbr_bw_hi		= (u32)(bw >> 32);
		info->bbr.bbr_min_rtt		= bbr->min_rtt_us;
		info->bbr.bbr_pacing_gain	= bbr->pacing_gain;
		info->bbr.bbr_cwnd_gain		= bbr->cwnd_gain;
		*attr = INET_DIAG_BBRINFO;
		return sizeof(info->bbr);
	}
	return 0;
}

static void bbr3_set_state(struct sock *sk, u8 new_state)
{
	struct bbr3 *bbr = inet_csk_ca(sk);

	if (new_state == TCP_CA_Loss) {
		struct tcp_sock *tp = tcp_sk(sk);
		u32 ref_cwnd = max(tp->snd_cwnd, bbr->prior_cwnd);
		u32 max_hi = min(tp->snd_cwnd_clamp, ~0U - 1);

		bbr->prev_ca_state = TCP_CA_Loss;
		bbr->full_bw = 0;
		if (bbr3_full_bw_reached(sk)) {
			bbr->inflight_hi = min(max_t(u32,
				((u64)ref_cwnd * bbr3_beta) >> BBR_SCALE,
				bbr3_cwnd_min_target), max_hi);
			bbr->probe_up_cnt = max(ref_cwnd, bbr3_cwnd_min_target);
			bbr->probe_up_acked = 0;
			bbr->probe_up_rounds = 1;
		}
	}
}

static struct tcp_congestion_ops tcp_bbr3_cong_ops __read_mostly = {
	.flags		= TCP_CONG_NON_RESTRICTED,
	.name		= "bbr3",
	.owner		= THIS_MODULE,
	.init		= bbr3_init,
	.cong_control	= bbr3_main,
	.sndbuf_expand	= bbr3_sndbuf_expand,
	.undo_cwnd	= bbr3_undo_cwnd,
	.cwnd_event	= bbr3_cwnd_event,
	.ssthresh	= bbr3_ssthresh,
	.min_tso_segs	= bbr3_min_tso_segs,
	.get_info	= bbr3_get_info,
	.set_state	= bbr3_set_state,
};

static int __init bbr3_register(void)
{
	BUILD_BUG_ON(sizeof(struct bbr3) > ICSK_CA_PRIV_SIZE);
	return tcp_register_congestion_control(&tcp_bbr3_cong_ops);
}

static void __exit bbr3_unregister(void)
{
	tcp_unregister_congestion_control(&tcp_bbr3_cong_ops);
}

module_init(bbr3_register);
module_exit(bbr3_unregister);

MODULE_AUTHOR("Google BBR Team / EscapeV 5.4 Port");
MODULE_LICENSE("Dual BSD/GPL");
MODULE_DESCRIPTION("TCP BBRv3 Congestion Control (on-demand)");
