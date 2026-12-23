/*
 * usb_pd_policy_manager.h
 *
 *  Created on: Mar 27, 2017
 *      Author: a0220433
 */

#ifndef SRC_PDLIB_USB_PD_POLICY_MANAGER_H_
#define SRC_PDLIB_USB_PD_POLICY_MANAGER_H_
#include <linux/device.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/delay.h>
#include <linux/version.h>
#include <linux/workqueue.h>
#include <linux/power_supply.h>

#define IIO_SECOND_CHANNEL_OFFSET 15
enum pm_state {
    PD_PM_STATE_ENTRY,
    PD_PM_STATE_FC2_ENTRY,
    PD_PM_STATE_FC2_ENTRY_1,
    PD_PM_STATE_FC2_ENTRY_2,
    PD_PM_STATE_FC2_ENTRY_3,
    PD_PM_STATE_FC2_TUNE,
    PD_PM_STATE_FC2_EXIT,
};

#define	BAT_OVP_FAULT_SHIFT         0
#define	BAT_OCP_FAULT_SHIFT         1
#define	BUS_OVP_FAULT_SHIFT         2
#define	BUS_OCP_FAULT_SHIFT         3
#define	BAT_THERM_FAULT_SHIFT       4
#define	BUS_THERM_FAULT_SHIFT       5
#define	DIE_THERM_FAULT_SHIFT       6

#define	BAT_OVP_FAULT_MASK          (1 << BAT_OVP_FAULT_SHIFT)
#define	BAT_OCP_FAULT_MASK          (1 << BAT_OCP_FAULT_SHIFT)
#define	BUS_OVP_FAULT_MASK          (1 << BUS_OVP_FAULT_SHIFT)
#define	BUS_OCP_FAULT_MASK          (1 << BUS_OCP_FAULT_SHIFT)
#define	BAT_THERM_FAULT_MASK        (1 << BAT_THERM_FAULT_SHIFT)
#define	BUS_THERM_FAULT_MASK        (1 << BUS_THERM_FAULT_SHIFT)
#define	DIE_THERM_FAULT_MASK        (1 << DIE_THERM_FAULT_SHIFT)

#define	BAT_OVP_ALARM_SHIFT         0
#define	BAT_OCP_ALARM_SHIFT         1
#define	BUS_OVP_ALARM_SHIFT         2
#define	BUS_OCP_ALARM_SHIFT         3
#define	BAT_THERM_ALARM_SHIFT       4
#define	BUS_THERM_ALARM_SHIFT       5
#define	DIE_THERM_ALARM_SHIFT       6
#define BAT_UCP_ALARM_SHIFT         7

#define	BAT_OVP_ALARM_MASK          (1 << BAT_OVP_ALARM_SHIFT)
#define	BAT_OCP_ALARM_MASK          (1 << BAT_OCP_ALARM_SHIFT)
#define	BUS_OVP_ALARM_MASK          (1 << BUS_OVP_ALARM_SHIFT)
#define	BUS_OCP_ALARM_MASK          (1 << BUS_OCP_ALARM_SHIFT)
#define	BAT_THERM_ALARM_MASK        (1 << BAT_THERM_ALARM_SHIFT)
#define	BUS_THERM_ALARM_MASK        (1 << BUS_THERM_ALARM_SHIFT)
#define	DIE_THERM_ALARM_MASK        (1 << DIE_THERM_ALARM_SHIFT)
#define	BAT_UCP_ALARM_MASK          (1 << BAT_UCP_ALARM_SHIFT)

#define VBAT_REG_STATUS_SHIFT       0
#define IBAT_REG_STATUS_SHIFT       1

#define VBAT_REG_STATUS_MASK        (1 << VBAT_REG_STATUS_SHIFT)
#define IBAT_REG_STATUS_MASK        (1 << VBAT_REG_STATUS_SHIFT)


struct sw_device {
    bool charge_enabled;
};

struct cp_device {
    bool charge_enabled;

    bool batt_pres;
    bool vbus_pres;

    /* alarm/fault status */
    bool bat_ovp_fault;
    bool bat_ocp_fault;
    bool bus_ovp_fault;
    bool bus_ocp_fault;

    bool bat_ovp_alarm;
    bool bat_ocp_alarm;
    bool bus_ovp_alarm;
    bool bus_ocp_alarm;

    bool bat_ucp_alarm;

    bool bat_therm_alarm;
    bool bus_therm_alarm;
    bool die_therm_alarm;

    bool bat_therm_fault;
    bool bus_therm_fault;
    bool die_therm_fault;

    bool therm_shutdown_flag;
    bool therm_shutdown_stat;

    bool vbat_reg;
    bool ibat_reg;

    int  vout_volt;
    int  vbat_volt;
    int  vbat_cp;
    int  vbus_volt;
    int  vbus_volt_old;
    int  batt_temp;
    int  set_ibat_cur;
    int  batt_volt_max;
    int  ibat_curr;
    int  ibat_curr_cp;
    int  ibat_curr_sw;
    int  ibus_curr;
    int  ibus_curr_cp;
    int  ibus_curr_sw;
    int  battery_cycle;

    int  vbus_error_low;
    int	 vbus_error_high;

    int  bat_temp; 
    int  bus_temp;
    int  die_temp;
};

#define PM_STATE_LOG_MAX    32
struct fc_step {
	int max;	/* upper bound, battery mV or 0.1 C */
	int ma;		/* battery current cap */
};

struct fc_cfg {
	bool dual;		/* master + slave pumps */
	int pps_curr_max_ma;	/* stock bus_curr_lp_lmt */
	int ibat_max_ma;	/* stock BATT_FAST_CHG_CURR */
	int vbat_cv_mv;
	int vbat_max_mv;	/* stock float voltage */
	int vbat_cp_max_mv;	/* below the pump battery OVP alarm */
	int taper_ma;		/* stock fc2_taper_current */
	int aged_mv;		/* first CC step after FC_AGED_CYCLES */
	const struct fc_step *cc;	/* pumps, by battery voltage */
	int cold_ma;		/* pumps, 5 C to 10 C */
	int cool_ma;		/* pumps, 10 C to 15 C */
	const struct fc_step *jeita;	/* switching charger, by temperature */
	const int *therm;	/* thermal levels, stock thermal_mitigation */
	int therm_n;
};

struct usbpd_pm {
	const struct fc_cfg *cfg;
	int user_ua;		/* charging control limit */
	int cycles;
	struct delayed_work sw_work;
	int sw_ma;
	int sw_fv;
	bool sw_hot;

    struct power_supply *pps_psy;

    enum pm_state state;
    struct cp_device cp;
    struct cp_device cp_sec;

    struct sw_device sw;

    bool cp_sec_stopped;
    bool pd_active;
    bool pps_supported;
    bool is_pps_en_unlock;
    bool adapter_omf;
    bool psy_change_running;
    bool pps_leave;

    int	request_voltage;
    int	request_current;
    int request_voltage_old;
    int request_current_old;
    unsigned long last_request;
    int ibat_target;
    int therm_level;
    int soc;
    int tune_retry;
    int attempts;
    int status_err;
    int status_err_cnt;
    bool fault_latched;
    bool cable_limited;
    bool cable_r_known;
    struct {
        int n;			/* samples */
        int ibus;		/* mA, sum */
        int drop;		/* mV, sum */
    } cable[2];			/* low and high bus current windows */
    bool offline;
    unsigned long offline_at;
    bool awake;
    bool pumps_ok;
    bool sw_checked;

	int	apdo_min_volt;
    int	apdo_max_volt;
    int	apdo_max_curr;
    int	apdo_selected_pdo;

    int	adapter_voltage;
    int	adapter_current;
    int	adapter_ptf;

    struct workqueue_struct *wq;
    struct delayed_work pm_work;

    struct notifier_block nb;

    //struct work_struct cp_psy_change_work;
    struct work_struct usb_psy_change_work;
    spinlock_t psy_change_lock;

	struct power_supply *sw_psy;
	struct power_supply *fc_psy;
	struct power_supply *bms_psy;

	int pps_temp_flag;
	int voltage_max;
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 4, 0))
	struct iio_channel	**cp_iio;
	struct iio_channel	**cp_sec_iio;
	struct platform_device *pdev;
	struct device *dev;
	struct fwnode_handle *pumps;
	int shutdown_flag;
#else
    struct power_supply *cp_psy;
    struct power_supply *cp_sec_psy;
#endif
	bool isln8000flg;
};

struct pdpm_config {
    int	bat_volt_lp_lmt; /*bat volt loop limit*/
    int	bat_curr_lp_lmt;
    int	bus_volt_lp_lmt;
    int	bus_curr_lp_lmt;

    int	fc2_taper_current;
    int	fc2_steps;

    int	min_adapter_volt_required;
    int min_adapter_curr_required;

    int	min_vbat_for_cp;

    bool cp_sec_enable;
    bool fc2_disable_sw;		/* disable switching charger during flash charge*/

};

#endif /* SRC_PDLIB_USB_PD_POLICY_MANAGER_H_ */
