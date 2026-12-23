
#define pr_fmt(fmt)	"[USBPD-PM]: %s: " fmt, __func__

#include <linux/slab.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/power_supply.h>
#include <linux/delay.h>
#include <linux/workqueue.h>
#include <linux/platform_device.h>
#include <linux/pm_wakeup.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/thermal.h>
#include <linux/iio/iio.h>
#include <dt-bindings/iio/qti_power_supply_iio.h>
#include <linux/iio/consumer.h>
#include "pd_policy_manager.h"

#define PCA_PPS_CMD_RETRY_COUNT	3

#define PD_SRC_PDO_TYPE_FIXED       0
#define PD_SRC_PDO_TYPE_BATTERY     1
#define PD_SRC_PDO_TYPE_VARIABLE    2
#define PD_SRC_PDO_TYPE_AUGMENTED   3

enum {
    PM_ALGO_RET_OK,
    PM_ALGO_RET_THERM_FAULT,
    PM_ALGO_RET_OTHER_FAULT,
    PM_ALGO_RET_CHG_DISABLED,
    PM_ALGO_RET_TAPER_DONE,
    PM_ALGO_RET_PPS_LOST,
};

static struct usbpd_pm *__pdpm;

static int fc2_taper_timer;

enum cp_iio_type {
	CP_MASTER,
	CP_SLAVE,
};

enum cp_iio_channels {
	CHARGE_PUMP_PRESENT,
	CHARGE_PUMP_CHARGING_ENABLED,
	CHARGE_PUMP_STATUS,
	CHARGE_PUMP_SC_BATTERY_PRESENT,
	CHARGE_PUMP_SC_VBUS_PRESENT,
	CHARGE_PUMP_SC_BATTERY_VOLTAGE,
	CHARGE_PUMP_SC_BATTERY_CURRENT,
	CHARGE_PUMP_SC_BATTERY_TEMPERATURE,
	CHARGE_PUMP_SC_BUS_VOLTAGE,
	CHARGE_PUMP_SC_BUS_CURRENT,
	CHARGE_PUMP_SC_BUS_TEMPERATURE,
	CHARGE_PUMP_SC_DIE_TEMPERATURE,
	CHARGE_PUMP_SC_ALARM_STATUS,
	CHARGE_PUMP_SC_FAULT_STATUS,
	CHARGE_PUMP_SC_VBUS_ERROR_STATUS,
	CHARGE_PUMP_LN_PRESENT,
	CHARGE_PUMP_LN_CHARGING_ENABLED,
	CHARGE_PUMP_LN_STATUS,
	CHARGE_PUMP_LN_BATTERY_PRESENT,
	CHARGE_PUMP_LN_VBUS_PRESENT,
	CHARGE_PUMP_LN_BATTERY_VOLTAGE,
	CHARGE_PUMP_LN_BATTERY_CURRENT,
	CHARGE_PUMP_LN_BATTERY_TEMPERATURE,
	CHARGE_PUMP_LN_BUS_VOLTAGE,
	CHARGE_PUMP_LN_BUS_CURRENT,
	CHARGE_PUMP_LN_BUS_TEMPERATURE,
	CHARGE_PUMP_LN_DIE_TEMPERATURE,
	CHARGE_PUMP_LN_ALARM_STATUS,
	CHARGE_PUMP_LN_FAULT_STATUS,
	CHARGE_PUMP_LN_VBUS_ERROR_STATUS,
};

static const char * const cp_iio_chan_name[] = {
	[CHARGE_PUMP_PRESENT] = "present",
	[CHARGE_PUMP_CHARGING_ENABLED] = "charging_enabled",
	[CHARGE_PUMP_STATUS] = "status",
	[CHARGE_PUMP_SC_BATTERY_PRESENT] = "sc_battery_present",
	[CHARGE_PUMP_SC_VBUS_PRESENT] = "sc_vbus_present",
	[CHARGE_PUMP_SC_BATTERY_VOLTAGE] = "sc_battery_voltage",
	[CHARGE_PUMP_SC_BATTERY_CURRENT] = "sc_battery_current",
	[CHARGE_PUMP_SC_BATTERY_TEMPERATURE] = "sc_battery_temperature",
	[CHARGE_PUMP_SC_BUS_VOLTAGE] = "sc_bus_voltage",
	[CHARGE_PUMP_SC_BUS_CURRENT] = "sc_bus_current",
	[CHARGE_PUMP_SC_BUS_TEMPERATURE] = "sc_bus_temperature",
	[CHARGE_PUMP_SC_DIE_TEMPERATURE] = "sc_die_temperature",
	[CHARGE_PUMP_SC_ALARM_STATUS] = "sc_alarm_status",
	[CHARGE_PUMP_SC_FAULT_STATUS] = "sc_fault_status",
	[CHARGE_PUMP_SC_VBUS_ERROR_STATUS] = "sc_vbus_error_status",
	[CHARGE_PUMP_LN_PRESENT] = "ln_present",
	[CHARGE_PUMP_LN_CHARGING_ENABLED] = "ln_charging_enabled",
	[CHARGE_PUMP_LN_STATUS] = "status",
	[CHARGE_PUMP_LN_BATTERY_PRESENT] = "ln_battery_present",
	[CHARGE_PUMP_LN_VBUS_PRESENT] = "ln_vbus_present",
	[CHARGE_PUMP_LN_BATTERY_VOLTAGE] = "ln_battery_voltage",
	[CHARGE_PUMP_LN_BATTERY_CURRENT] = "ln_battery_current",
	[CHARGE_PUMP_LN_BATTERY_TEMPERATURE] = "ln_battery_temperature",
	[CHARGE_PUMP_LN_BUS_VOLTAGE] = "ln_bus_voltage",
	[CHARGE_PUMP_LN_BUS_CURRENT] = "ln_bus_current",
	[CHARGE_PUMP_LN_BUS_TEMPERATURE] = "ln_bus_temperature",
	[CHARGE_PUMP_LN_DIE_TEMPERATURE] = "ln_die_temperature",
	[CHARGE_PUMP_LN_ALARM_STATUS] = "ln_alarm_status",
	[CHARGE_PUMP_LN_FAULT_STATUS] = "ln_fault_status",
	[CHARGE_PUMP_LN_VBUS_ERROR_STATUS] = "ln_vbus_error_status",
};

static const char * const cp_sec_iio_chan_name[] = {
	[CHARGE_PUMP_PRESENT] = "present_slave",
	[CHARGE_PUMP_CHARGING_ENABLED] = "charging_enabled_slave",
	[CHARGE_PUMP_STATUS] = "status_slave",
	[CHARGE_PUMP_SC_BATTERY_PRESENT] = "sc_battery_present_slave",
	[CHARGE_PUMP_SC_VBUS_PRESENT] = "sc_vbus_present_slave",
	[CHARGE_PUMP_SC_BATTERY_VOLTAGE] = "sc_battery_voltage_slave",
	[CHARGE_PUMP_SC_BATTERY_CURRENT] = "sc_battery_current_slave",
	[CHARGE_PUMP_SC_BATTERY_TEMPERATURE] = "sc_battery_temperature_slave",
	[CHARGE_PUMP_SC_BUS_VOLTAGE] = "sc_bus_voltage_slave",
	[CHARGE_PUMP_SC_BUS_CURRENT] = "sc_bus_current_slave",
	[CHARGE_PUMP_SC_BUS_TEMPERATURE] = "sc_bus_temperature_slave",
	[CHARGE_PUMP_SC_DIE_TEMPERATURE] = "sc_die_temperature_slave",
	[CHARGE_PUMP_SC_ALARM_STATUS] = "sc_alarm_status_slave",
    [CHARGE_PUMP_SC_FAULT_STATUS] = "sc_fault_status_slave",
	[CHARGE_PUMP_SC_VBUS_ERROR_STATUS] = "sc_vbus_error_status_slave",
	[CHARGE_PUMP_LN_PRESENT] = "ln_present_slave",
	[CHARGE_PUMP_LN_CHARGING_ENABLED] = "ln_charging_enabled_slave",
	[CHARGE_PUMP_LN_STATUS] = "ln_status_slave",
	[CHARGE_PUMP_LN_BATTERY_PRESENT] = "ln_battery_present_slave",
	[CHARGE_PUMP_LN_VBUS_PRESENT] = "ln_vbus_present_slave",
	[CHARGE_PUMP_LN_BATTERY_VOLTAGE] = "ln_battery_voltage_slave",
	[CHARGE_PUMP_LN_BATTERY_CURRENT] = "ln_battery_current_slave",
	[CHARGE_PUMP_LN_BATTERY_TEMPERATURE] = "ln_battery_temperature_slave",
	[CHARGE_PUMP_LN_BUS_VOLTAGE] = "ln_bus_voltage_slave",
	[CHARGE_PUMP_LN_BUS_CURRENT] = "ln_bus_current_slave",
	[CHARGE_PUMP_LN_BUS_TEMPERATURE] = "ln_bus_temperature_slave",
	[CHARGE_PUMP_LN_DIE_TEMPERATURE] = "ln_die_temperature_slave",
	[CHARGE_PUMP_LN_ALARM_STATUS] = "ln_alarm_status_slave",
    [CHARGE_PUMP_LN_FAULT_STATUS] = "ln_fault_status_slave",
	[CHARGE_PUMP_LN_VBUS_ERROR_STATUS] = "ln_vbus_error_status_slave",
};

static bool is_cp_chan_valid(struct usbpd_pm *chip,
		enum cp_iio_channels chan)
{
	int rc;

	if (IS_ERR(chip->cp_iio[chan]))
		return false;

	if (!chip->cp_iio[chan]) {
		chip->cp_iio[chan] = fwnode_iio_channel_get_by_name(chip->pumps,
					cp_iio_chan_name[chan]);
		if (IS_ERR(chip->cp_iio[chan])) {
			rc = PTR_ERR(chip->cp_iio[chan]);
			if (rc == -EPROBE_DEFER)
				chip->cp_iio[chan] = NULL;
			pr_err("Failed to get IIO channel %s, rc=%d\n",
				cp_iio_chan_name[chan], rc);
			return false;
		}
	}

	return true;
}

static bool is_cp_psy_chan_valid(struct usbpd_pm *chip,
		enum cp_iio_channels chan)
{
	int rc;

	if (IS_ERR(chip->cp_sec_iio[chan]))
		return false;

	if (!chip->cp_sec_iio[chan]) {
		chip->cp_sec_iio[chan] = fwnode_iio_channel_get_by_name(chip->pumps,
					cp_sec_iio_chan_name[chan]);
		if (IS_ERR(chip->cp_sec_iio[chan])) {
			rc = PTR_ERR(chip->cp_sec_iio[chan]);
			if (rc == -EPROBE_DEFER)
				chip->cp_sec_iio[chan] = NULL;
			pr_err("Failed to get IIO channel %s, rc=%d\n",
				cp_sec_iio_chan_name[chan], rc);
			return false;
		}
	}

	return true;
}

int usbpd_get_iio_channel(struct usbpd_pm *chg,
			enum cp_iio_type type, int channel, int *val)
{
	struct iio_channel *iio_chan_list;
	int rc;

	if(chg->shutdown_flag)
		return -ENODEV;

	switch (type) {
	case CP_MASTER:
		if (!chg->isln8000flg) {
			if (!is_cp_chan_valid(chg, channel))
				return -ENODEV;
			iio_chan_list = chg->cp_iio[channel];
		} else {
			if (!is_cp_chan_valid(chg, (channel + IIO_SECOND_CHANNEL_OFFSET)))
				return -ENODEV;
			iio_chan_list = chg->cp_iio[channel + IIO_SECOND_CHANNEL_OFFSET];
		}
		break;
	case CP_SLAVE:
		if (!chg->isln8000flg) {
			if (!is_cp_psy_chan_valid(chg, channel))
				return -ENODEV;
			iio_chan_list = chg->cp_sec_iio[channel];
		} else {
			if (!is_cp_psy_chan_valid(chg, (channel + IIO_SECOND_CHANNEL_OFFSET)))
				return -ENODEV;
			iio_chan_list = chg->cp_sec_iio[channel + IIO_SECOND_CHANNEL_OFFSET];
		}
		break;
	default:
		pr_err_ratelimited("iio_type %d is not supported\n", type);
		return -EINVAL;
	}

	rc = iio_read_channel_processed(iio_chan_list, val);

	return rc < 0 ? rc : 0;
}

int usbpd_set_iio_channel(struct usbpd_pm *chg,
			enum cp_iio_type type, int channel, int val)
{
	struct iio_channel *iio_chan_list;
	int rc;

	if(chg->shutdown_flag)
		return -ENODEV;

	switch (type) {
	case CP_MASTER:
		if (!chg->isln8000flg) {
			if (!is_cp_chan_valid(chg, channel))
				return -ENODEV;
			iio_chan_list = chg->cp_iio[channel];
		} else {
			if (!is_cp_chan_valid(chg, (channel + IIO_SECOND_CHANNEL_OFFSET)))
				return -ENODEV;
			iio_chan_list = chg->cp_iio[channel + IIO_SECOND_CHANNEL_OFFSET];
		}
		break;
	case CP_SLAVE:
		if (!chg->isln8000flg) {
			if (!is_cp_psy_chan_valid(chg, channel))
				return -ENODEV;
			iio_chan_list = chg->cp_sec_iio[channel];
		} else {
			if (!is_cp_psy_chan_valid(chg, (channel + IIO_SECOND_CHANNEL_OFFSET)))
				return -ENODEV;
			iio_chan_list = chg->cp_sec_iio[channel + IIO_SECOND_CHANNEL_OFFSET];
		}
		break;
	default:
		pr_err_ratelimited("iio_type %d is not supported\n", type);
		return -EINVAL;
	}

	rc = iio_write_channel_raw(iio_chan_list, val);

	return rc < 0 ? rc : 0;
}

/*******************************PD API******************************/
/* TCPM source power supply online states */
#define TCPM_PSY_OFFLINE		0
#define TCPM_PSY_FIXED_ONLINE		1
#define TCPM_PSY_PROG_ONLINE		2

/* offline for longer than a PD hard reset: the charger was unplugged */
#define FC_UNPLUG_MS			3000
#define FC_PPS_VOLT_MAX_MV		11000

static int usbpd_pps_get_prop(struct usbpd_pm *pdpm,
				enum power_supply_property psp, int *val)
{
	union power_supply_propval pval = {0,};
	int ret;

	if (!pdpm->pps_psy)
		return -ENODEV;

	ret = power_supply_get_property(pdpm->pps_psy, psp, &pval);
	if (!ret)
		*val = pval.intval;

	return ret;
}

static int usbpd_pps_set_prop(struct usbpd_pm *pdpm,
				enum power_supply_property psp, int val)
{
	union power_supply_propval pval = { .intval = val };

	if (!pdpm->pps_psy)
		return -ENODEV;

	return power_supply_set_property(pdpm->pps_psy, psp, &pval);
}

static inline int check_typec_attached_snk(struct usbpd_pm *pdpm)
{
    int online = TCPM_PSY_OFFLINE;

    if (usbpd_pps_get_prop(pdpm, POWER_SUPPLY_PROP_ONLINE, &online) ||
        online == TCPM_PSY_OFFLINE)
        return -EINVAL;
    return 0;
}

static int usbpd_pps_enable_charging(struct usbpd_pm *pdpm, bool en,
				   u32 mV, u32 mA)
{
    int ret, cnt = 0;

    if (check_typec_attached_snk(pdpm) < 0)
        return -EINVAL;
    pr_debug("en = %d, %dmV, %dmA\n", en, mV, mA);

    do {
        if (cnt)
            msleep(50);
        ret = usbpd_pps_set_prop(pdpm, POWER_SUPPLY_PROP_ONLINE,
                                 en ? TCPM_PSY_PROG_ONLINE : TCPM_PSY_FIXED_ONLINE);
        cnt++;
    } while (ret && cnt < PCA_PPS_CMD_RETRY_COUNT);

    if (ret)
        pr_err("fail(%d)\n", ret);

    return ret;
}

static int usbpd_update_apdo_data(struct usbpd_pm *pdpm)
{
	int ret, val1;

	ret = usbpd_pps_get_prop(pdpm, POWER_SUPPLY_PROP_VOLTAGE_MAX, &val1);
	if (ret)
		return ret;
	pdpm->apdo_max_volt = val1 / 1000;

	ret = usbpd_pps_get_prop(pdpm, POWER_SUPPLY_PROP_VOLTAGE_MIN, &val1);
	if (ret)
		return ret;
	pdpm->apdo_min_volt = val1 / 1000;

	ret = usbpd_pps_get_prop(pdpm, POWER_SUPPLY_PROP_CURRENT_MAX, &val1);
	if (ret)
		return ret;
	pdpm->apdo_max_curr = val1 / 1000;

	return 0;
}

static int usbpd_get_pps_status(struct usbpd_pm *pdpm)
{
    int ret, online = TCPM_PSY_OFFLINE;

    if (check_typec_attached_snk(pdpm) < 0)
        return -EINVAL;

    if (!pdpm->is_pps_en_unlock) {
        pr_debug("pps en is locked\n");
        return -EINVAL;
    }

    /* TCPM selects the source APDO matching the requested voltage */
    ret = usbpd_pps_enable_charging(pdpm, true, 5000, 3000);
    if (ret)
        return ret;

    ret = usbpd_pps_get_prop(pdpm, POWER_SUPPLY_PROP_ONLINE, &online);
    if (ret)
        return ret;
    if (online != TCPM_PSY_PROG_ONLINE)
        return -EINVAL;

    ret = usbpd_update_apdo_data(pdpm);
    if (ret)
        return ret;

    pr_info("apdo %d mv ~ %d mv, %d ma\n",
           pdpm->apdo_min_volt, pdpm->apdo_max_volt, pdpm->apdo_max_curr);

    return 0;
}

static int usbpd_select_pdo(struct usbpd_pm *pdpm, u32 mV, u32 mA)
{
	bool need_volt, need_curr, lower_curr;
	int ret, cnt = 0;

	if (check_typec_attached_snk(pdpm) < 0)
		return -EINVAL;

	/* Never above 11 V nor the stock bus current nor the APDO current */
	mV = min_t(u32, mV, FC_PPS_VOLT_MAX_MV);
	if (pdpm->apdo_max_curr > 0)
		mA = min_t(u32, mA, min(pdpm->cfg->pps_curr_max_ma, pdpm->apdo_max_curr));
	else
		mA = min_t(u32, mA, pdpm->cfg->pps_curr_max_ma);

	need_curr = (mA != pdpm->request_current_old) || !pdpm->request_current_old;
	need_volt = (mV != pdpm->request_voltage_old) || !need_curr;
	lower_curr = need_curr && pdpm->request_current_old &&
		     mA < pdpm->request_current_old;

	pr_debug("%dmV, %dmA (v=%d c=%d)\n", mV, mA, need_volt, need_curr);

	do {
		if (cnt)
			msleep(50);
		ret = 0;
		if (lower_curr) {
			ret = usbpd_pps_set_prop(pdpm, POWER_SUPPLY_PROP_CURRENT_NOW,
						 mA * 1000);
			if (!ret && need_volt)
				ret = usbpd_pps_set_prop(pdpm, POWER_SUPPLY_PROP_VOLTAGE_NOW,
							 mV * 1000);
		} else {
			if (need_volt) {
				ret = usbpd_pps_set_prop(pdpm, POWER_SUPPLY_PROP_VOLTAGE_NOW,
							 mV * 1000);
				if (!ret && need_curr && !usbpd_update_apdo_data(pdpm) &&
				    pdpm->apdo_max_curr > 0)
					mA = min_t(u32, mA,
						   min(pdpm->cfg->pps_curr_max_ma,
						       pdpm->apdo_max_curr));
			}
			if (!ret && need_curr)
				ret = usbpd_pps_set_prop(pdpm, POWER_SUPPLY_PROP_CURRENT_NOW,
							 mA * 1000);
		}
		cnt++;
	} while (ret && cnt < PCA_PPS_CMD_RETRY_COUNT);

	if (ret) {
		pr_err("fail(%d)\n", ret);
	} else {
		pdpm->request_voltage = mV;
		pdpm->request_current = mA;
		/* the APDO may change with the requested voltage */
		ret = usbpd_update_apdo_data(pdpm);
	}

	return ret;
}

static void usbpd_update_pps_state(struct usbpd_pm *pdpm)
{
    int online = TCPM_PSY_OFFLINE;
    int usb_type = POWER_SUPPLY_USB_TYPE_UNKNOWN;

    usbpd_pps_get_prop(pdpm, POWER_SUPPLY_PROP_ONLINE, &online);
    usbpd_pps_get_prop(pdpm, POWER_SUPPLY_PROP_USB_TYPE, &usb_type);

    if (online == TCPM_PSY_OFFLINE) {
        if (pdpm->is_pps_en_unlock)
            pr_info("detached\n");
        pdpm->is_pps_en_unlock = false;
        if (!pdpm->offline) {
            pdpm->offline = true;
            pdpm->offline_at = jiffies;
        }
        return;
    }

    /* a hard reset drops the contract briefly: only an unplug clears faults */
    if (pdpm->offline && time_after(jiffies, pdpm->offline_at +
                                    msecs_to_jiffies(FC_UNPLUG_MS))) {
        pdpm->fault_latched = false;
        pdpm->attempts = 0;
        pdpm->cable_limited = false;
        pdpm->cable_r_known = false;
        memset(pdpm->cable, 0, sizeof(pdpm->cable));
    }
    pdpm->offline = false;

    if (usb_type == POWER_SUPPLY_USB_TYPE_PD_PPS) {
        if (!pdpm->is_pps_en_unlock) {
            pr_info("en unlock\n");
            pdpm->is_pps_en_unlock = true;
        }
    } else {
        pdpm->is_pps_en_unlock = false;
    }
}

/************************wt API***************************/
static struct power_supply *usbpd_get_psy(struct usbpd_pm *pdpm,
					  struct power_supply **psy,
					  const char *prop)
{
	struct power_supply *p;

	if (!*psy) {
		p = power_supply_get_by_phandle(pdpm->dev->of_node, prop);
		if (IS_ERR_OR_NULL(p))
			pr_err("%s power supply not found\n", prop);
		else
			*psy = p;
	}

	return *psy;
}

static int usbpd_get_psy_prop(struct usbpd_pm *pdpm, struct power_supply **psy,
			      const char *prop, enum power_supply_property psp,
			      int *val)
{
	union power_supply_propval pval = {0,};
	int ret;

	if (!usbpd_get_psy(pdpm, psy, prop))
		return -ENODEV;

	ret = power_supply_get_property(*psy, psp, &pval);
	if (!ret)
		*val = pval.intval;

	return ret;
}

#define usbpd_get_bms_prop(pdpm, psp, val) \
	usbpd_get_psy_prop(pdpm, &(pdpm)->bms_psy, "fuel-gauge", psp, val)
#define usbpd_get_main_prop(pdpm, psp, val) \
	usbpd_get_psy_prop(pdpm, &(pdpm)->sw_psy, "main-charger", psp, val)

static int usbpd_set_main_prop(struct usbpd_pm *pdpm,
			       enum power_supply_property psp, int val)
{
	union power_supply_propval pval = { .intval = val };

	if (!usbpd_get_psy(pdpm, &pdpm->sw_psy, "main-charger"))
		return -ENODEV;

	return power_supply_set_property(pdpm->sw_psy, psp, &pval);
}

static int usbpd_pm_enable_sw(struct usbpd_pm *pdpm, bool en)
{
	int ret;

	ret = usbpd_set_main_prop(pdpm, POWER_SUPPLY_PROP_ONLINE, en);
	if (ret < 0) {
		pr_err("%s hz fail(%d)\n", en ? "exit" : "enter", ret);
		return ret;
	}

	pdpm->sw.charge_enabled = en;
	pr_info("en = %d\n", en);

	return 0;
}

/*
 * Get ibus current of switching charger
 *
*/
/*
static int usbpd_pm_update_sw_status(struct usbpd_pm *pdpm)
{
	int ret, ibus;

	ret = charger_dev_get_adc(pdpm->sw_chg, PCA_ADCCHAN_IBUS, &ibus,
				   &ibus);
	if (ret < 0) {
		pr_err("get swchg ibus fail(%d)\n", ret);
		return ret;
	}
	pdpm->sw.ibus_curr = ibus / 1000;

	return ret;
}
*/
static void usbpd_check_tcpc(struct usbpd_pm *pdpm)
{
    struct power_supply *psy;

    if (!pdpm->pps_psy) {
        psy = power_supply_get_by_phandle(pdpm->dev->of_node, "tcpc");
        if (IS_ERR_OR_NULL(psy))
            pr_err("get tcpc power supply fail\n");
        else
            pdpm->pps_psy = psy;
    }
}

/*
static void usbpd_check_pca_chg_swchg(struct usbpd_pm *pdpm)
{
	if (!pdpm->sw_chg) {
		pdpm->sw_chg = get_charger_by_name("primary_chg");
		if (!pdpm->sw_chg) {
			pr_err("get primary_chg fail\n");
		}
	}
}
*/

static int usbpd_pm_check_sw_enabled(struct usbpd_pm *pdpm)
{
	int ret, online;

	ret = usbpd_get_main_prop(pdpm, POWER_SUPPLY_PROP_ONLINE, &online);
	if (!ret)
		pdpm->sw.charge_enabled = !!online;

	return ret;
}

/*
 * Charge pump policy.
 *
 * The pumps are 2:1 dividers (two in parallel on veux, one on gemstone):
 * Ibat ~= 2 x Ibus and Vbus ~= 2 x Vbat.  Limits, all from the stock 5.4
 * kernels (veux-r-oss pd_policy_manager/wt_chg, sunstone-u-oss
 * pd_policy_manager/hq_charger_manager), applied whatever the charger
 * advertises:
 *
 * - PPS request: <= 11 V and <= min(PPS cap, APDO current).  The cap is 3 A on
 *   gemstone.  On veux it is 5 A: TCPM does no SOP' cable discovery, but a
 *   source only offers more than 3 A after reading a 5 A cable e-marker.
 *   There is no Xiaomi adapter authentication, so never above 5 A.  As a
 *   non-compliant source could still offer it over a 3 A cable, more than
 *   3 A also needs a measured cable resistance at or below
 *   cable_r_max_mohm.  It is the slope of the drop (last PPS voltage request
 *   minus the pump VBUS) against both pumps' bus current during the ramp:
 *   mean drop and current over 3 to 16 loops with 1.0-1.8 A, then over 3 to
 *   16 loops with >= 2.2 A, R = (D2 - D1) / (I2 - I1) with I2 - I1 >= 800 mA,
 *   so a constant source offset cancels.  Unknown, negative, above the limit
 *   or with the parameter at 0, the cap stays at 3 A (until unplug when
 *   above the limit).
 * - Bus current: <= 3.3 A per pump, stop above 3.6 A (bus OCP alarm 3.5 A,
 *   OCP 3.75 A in DT).
 * - Battery current: <= 2 x PPS current x 95 %, ramped up by 500 mA per step
 *   from 1 A, capped by the stock CC table (by battery voltage, lower first
 *   step after 100 cycles), the stock cold steps, the thermal level and the
 *   charging control limit.
 * - Battery voltage (gauge): CV a few tens of mV below the stock float voltage
 *   (4.40 V below 15 C), pumps stop at the float voltage, or when the pump
 *   itself reads close to its battery OVP.  Gauge and pump readings must
 *   agree within 200 mV plus 50 mOhm of path drop.
 * - Battery temperature: pumps from 5 C to 48 C, only started below 45 C.
 * - Any read error, missing pump, pump fault, unexpected reading or PPS
 *   failure: pumps off, back to the fixed contract and the switching
 *   charger, and no new attempt until the charger is unplugged.
 *
 * Without pumps the switching charger current follows the stock JEITA table,
 * the thermal level and the charging control limit, and its float voltage
 * drops to 4.1 V above 48 C like stock.
 */
#define FC_PPS_CURR_START_MA		1500
#define FC_PPS_CURR_STEP_MA		250
#define FC_PPS_CURR_SAFE_MA		3000
#define FC_CABLE_R_IBUS_MIN_MA		1000
#define FC_CABLE_R_LOW_MAX_MA		1800
#define FC_CABLE_R_HIGH_MIN_MA		2200
#define FC_CABLE_R_DELTA_MIN_MA		800
#define FC_CABLE_R_SAMPLES_MIN		3
#define FC_CABLE_R_SAMPLES_MAX		16
#define FC_APDO_VOLT_MIN_MV		9500
#define FC_APDO_CURR_MIN_MA		2000
#define FC_IBUS_PUMP_MAX_MA		3300
#define FC_IBUS_PUMP_TRIP_MA		3600
#define FC_IBUS_SEC_STOP_MA		750
#define FC_IBAT_START_MA		1000
#define FC_IBAT_RAMP_MA			500
#define FC_IBAT_TRIP_MARGIN_MA		1000
#define FC_VBAT_MIN_MV			3500
#define FC_VBAT_CV_COLD_MV		4400
#define FC_VBAT_MISMATCH_MV		200
#define FC_VBAT_PATH_MOHM		50
#define FC_VBUS_STEP_MV			20
#define FC_VBUS_INIT_UP_MV		400
#define FC_VBUS_TRIP_MARGIN_MV		500
#define FC_TEMP_MIN			50	/* 0.1 C */
#define FC_TEMP_COLD			100
#define FC_TEMP_COOL			150
#define FC_TEMP_START_MAX		450
#define FC_TEMP_MAX			480
#define FC_SOC_MAX			98
#define FC_AGED_CYCLES			100
#define FC_KEEPALIVE_MS			5000
#define FC_LOOP_MS			500
#define FC_IDLE_LOOP_MS			5000
#define FC_TAPER_LOOPS			(5000 / FC_LOOP_MS)
#define FC_TUNE_RETRIES			30
#define FC_ENABLE_RETRIES		3
#define FC_MAX_ATTEMPTS			3
#define FC_STATUS_ERRS			3
#define FC_VBAT_ENTRY_MISMATCH_MV	100
#define SW_LOOP_MS			10000
#define SW_HOT_TEMP			480
#define SW_HOT_CLR_TEMP			460
#define SW_HOT_FV_UV			4100000

static const struct fc_step veux_cc[] = {
	{ 4175, 12200 }, { 4285, 8620 }, { 4385, 7150 }, { INT_MAX, 5680 },
};

static const struct fc_step veux_jeita[] = {
	{ -100, 0 }, { 0, 710 }, { 50, 2450 }, { 100, 3500 }, { 480, 5700 },
	{ 580, 2450 }, { INT_MAX, 0 },
};

static const int veux_therm[] = {
	12400, 12000, 11500, 11000, 10500, 10000, 9500, 9000, 8500, 8000,
	7500, 7000, 6500, 6000, 5500, 5000, 4500, 4000, 3500, 3000,
	2500, 2000, 1500, 1000, 500,
};

static const struct fc_cfg veux_cfg = {
	.dual = true,
	.pps_curr_max_ma = 5000,
	.ibat_max_ma = 9500,
	.vbat_cv_mv = 4440,
	.vbat_max_mv = 4472,
	.vbat_cp_max_mv = 4550,
	.taper_ma = 2000,
	.aged_mv = 4125,
	.cc = veux_cc,
	.cold_ma = 3230,
	.cool_ma = 5680,
	.jeita = veux_jeita,
	.therm = veux_therm,
	.therm_n = ARRAY_SIZE(veux_therm),
};

static const struct fc_step gemstone_cc[] = {
	{ 4240, 5400 }, { 4440, 5300 }, { INT_MAX, 3900 },
};

static const struct fc_step gemstone_jeita[] = {
	{ -100, 0 }, { 0, 470 }, { 50, 896 }, { 100, 2350 }, { 150, 3820 },
	{ 480, 5300 }, { 600, 2450 }, { INT_MAX, 0 },
};

static const int gemstone_therm[] = {
	6000, 5400, 5000, 4500, 4000, 3500, 3000, 2700, 2500, 2300,
	2100, 1800, 1500, 900, 800, 500, 300,
};

static const struct fc_cfg gemstone_cfg = {
	.dual = false,
	.pps_curr_max_ma = 3000,
	.ibat_max_ma = 6000,
	.vbat_cv_mv = 4430,
	.vbat_max_mv = 4460,
	.vbat_cp_max_mv = 4500,	/* LN8000 variant: battery OVP alarm 4.525 V */
	.taper_ma = 2200,
	.aged_mv = 4200,
	.cc = gemstone_cc,
	.cold_ma = 2350,
	.cool_ma = 3820,
	.jeita = gemstone_jeita,
	.therm = gemstone_therm,
	.therm_n = ARRAY_SIZE(gemstone_therm),
};

static int fc_step_ma(const struct fc_step *t, int val)
{
	while (val >= t->max)
		t++;

	return t->ma;
}

static bool fc_enable = true;
static bool fc_debug;
module_param_named(debug, fc_debug, bool, 0644);
MODULE_PARM_DESC(debug, "Log every policy loop");

/*
 * Initial ceiling for >3 A PPS (derived from 5.4 veux ~143 mOhm total drop at
 * 4.47 A plus connector/cable margin; tune via cable_r_max_mohm if needed).
 */
static int fc_cable_r_max_mohm = 300;
module_param_named(cable_r_max_mohm, fc_cable_r_max_mohm, int, 0644);
MODULE_PARM_DESC(cable_r_max_mohm, "Max cable resistance for more than 3 A, 0: never");

static int fc_cable_r_mohm;
module_param_named(cable_r_mohm, fc_cable_r_mohm, int, 0444);
MODULE_PARM_DESC(cable_r_mohm, "Last measured cable resistance (slope)");

#define fc_dbg(fmt, ...)						\
do {									\
	if (fc_debug)							\
		pr_info(fmt, ##__VA_ARGS__);				\
	else								\
		pr_debug(fmt, ##__VA_ARGS__);				\
} while (0)

static int usbpd_pm_read(struct usbpd_pm *pdpm, enum cp_iio_type type,
			 int chan, int *val, int *err)
{
	int ret = usbpd_get_iio_channel(pdpm, type, chan, val);

	if (ret)
		*err = ret;

	return ret;
}

static void usbpd_pm_decode_alarm(struct cp_device *cp, int val)
{
	cp->bat_ovp_alarm = !!(val & BAT_OVP_ALARM_MASK);
	cp->bat_ocp_alarm = !!(val & BAT_OCP_ALARM_MASK);
	cp->bus_ovp_alarm = !!(val & BUS_OVP_ALARM_MASK);
	cp->bus_ocp_alarm = !!(val & BUS_OCP_ALARM_MASK);
	cp->bat_ucp_alarm = !!(val & BAT_UCP_ALARM_MASK);
	cp->bat_therm_alarm = !!(val & BAT_THERM_ALARM_MASK);
	cp->bus_therm_alarm = !!(val & BUS_THERM_ALARM_MASK);
	cp->die_therm_alarm = !!(val & DIE_THERM_ALARM_MASK);
}

static void usbpd_pm_decode_fault(struct cp_device *cp, int val)
{
	cp->bat_ovp_fault = !!(val & BAT_OVP_FAULT_MASK);
	cp->bat_ocp_fault = !!(val & BAT_OCP_FAULT_MASK);
	cp->bus_ovp_fault = !!(val & BUS_OVP_FAULT_MASK);
	cp->bus_ocp_fault = !!(val & BUS_OCP_FAULT_MASK);
	cp->bat_therm_fault = !!(val & BAT_THERM_FAULT_MASK);
	cp->bus_therm_fault = !!(val & BUS_THERM_FAULT_MASK);
	cp->die_therm_fault = !!(val & DIE_THERM_FAULT_MASK);
}

static bool usbpd_pm_cp_fault(struct cp_device *cp)
{
	return cp->bat_ovp_fault || cp->bat_ocp_fault || cp->bus_ovp_fault ||
	       cp->bus_ocp_fault || cp->bat_therm_fault ||
	       cp->bus_therm_fault || cp->die_therm_fault;
}

static bool usbpd_pm_cp_alarm(struct cp_device *cp)
{
	return cp->bat_ocp_alarm || cp->bus_ocp_alarm || cp->bus_ovp_alarm ||
	       cp->die_therm_alarm;
}

static int usbpd_pm_update_cp_status(struct usbpd_pm *pdpm)
{
	int err = 0, val;

	if (!usbpd_pm_read(pdpm, CP_MASTER, CHARGE_PUMP_SC_BATTERY_VOLTAGE,
			   &val, &err))
		pdpm->cp.vbat_cp = val;
	if (!usbpd_pm_read(pdpm, CP_MASTER, CHARGE_PUMP_SC_BUS_VOLTAGE,
			   &val, &err))
		pdpm->cp.vbus_volt = val;
	if (!usbpd_pm_read(pdpm, CP_MASTER, CHARGE_PUMP_SC_BUS_CURRENT,
			   &val, &err))
		pdpm->cp.ibus_curr = val;
	if (!usbpd_pm_read(pdpm, CP_MASTER, CHARGE_PUMP_SC_VBUS_ERROR_STATUS,
			   &val, &err)) {
		pdpm->cp.vbus_error_low = !pdpm->isln8000flg &&
					  ((val >> 5) & 0x01);
		pdpm->cp.vbus_error_high = !pdpm->isln8000flg &&
					   ((val >> 4) & 0x01);
	}
	if (!usbpd_pm_read(pdpm, CP_MASTER, CHARGE_PUMP_CHARGING_ENABLED,
			   &val, &err))
		pdpm->cp.charge_enabled = !!val;
	if (!usbpd_pm_read(pdpm, CP_MASTER, CHARGE_PUMP_SC_ALARM_STATUS,
			   &val, &err))
		usbpd_pm_decode_alarm(&pdpm->cp, val);
	if (!usbpd_pm_read(pdpm, CP_MASTER, CHARGE_PUMP_SC_FAULT_STATUS,
			   &val, &err))
		usbpd_pm_decode_fault(&pdpm->cp, val);

	return err;
}

static int usbpd_pm_update_cp_sec_status(struct usbpd_pm *pdpm)
{
	int err = 0, val;

	if (!pdpm->cfg->dual)
		return 0;

	if (!usbpd_pm_read(pdpm, CP_SLAVE, CHARGE_PUMP_SC_BUS_CURRENT,
			   &val, &err))
		pdpm->cp_sec.ibus_curr = val;
	if (!usbpd_pm_read(pdpm, CP_SLAVE, CHARGE_PUMP_CHARGING_ENABLED,
			   &val, &err))
		pdpm->cp_sec.charge_enabled = !!val;
	if (!usbpd_pm_read(pdpm, CP_SLAVE, CHARGE_PUMP_SC_ALARM_STATUS,
			   &val, &err))
		usbpd_pm_decode_alarm(&pdpm->cp_sec, val);
	if (!usbpd_pm_read(pdpm, CP_SLAVE, CHARGE_PUMP_SC_FAULT_STATUS,
			   &val, &err))
		usbpd_pm_decode_fault(&pdpm->cp_sec, val);

	return err;
}

static int usbpd_pm_enable_cp(struct usbpd_pm *pdpm, bool enable)
{
	return usbpd_set_iio_channel(pdpm, CP_MASTER,
				     CHARGE_PUMP_CHARGING_ENABLED, enable);
}

static int usbpd_pm_enable_cp_sec(struct usbpd_pm *pdpm, bool enable)
{
	if (!pdpm->cfg->dual)
		return 0;

	return usbpd_set_iio_channel(pdpm, CP_SLAVE,
				     CHARGE_PUMP_CHARGING_ENABLED, enable);
}

static int usbpd_pm_check_cp_enabled(struct usbpd_pm *pdpm)
{
	int ret, val1;

	ret = usbpd_get_iio_channel(pdpm, CP_MASTER,
				    CHARGE_PUMP_CHARGING_ENABLED, &val1);
	if (!ret)
		pdpm->cp.charge_enabled = !!val1;

	return ret;
}

static int usbpd_pm_check_cp_sec_enabled(struct usbpd_pm *pdpm)
{
	int ret, val1;

	if (!pdpm->cfg->dual)
		return 0;

	ret = usbpd_get_iio_channel(pdpm, CP_SLAVE,
				    CHARGE_PUMP_CHARGING_ENABLED, &val1);
	if (!ret)
		pdpm->cp_sec.charge_enabled = !!val1;

	return ret;
}

static int usbpd_update_bms(struct usbpd_pm *pdpm)
{
	int ret, val1;

	ret = usbpd_get_bms_prop(pdpm, POWER_SUPPLY_PROP_PRESENT, &val1);
	if (ret)
		return ret;
	if (!val1)
		return -ENODEV;

	ret = usbpd_get_bms_prop(pdpm, POWER_SUPPLY_PROP_CURRENT_NOW, &val1);
	if (ret)
		return ret;
	pdpm->cp.ibat_curr = val1 / 1000;

	ret = usbpd_get_bms_prop(pdpm, POWER_SUPPLY_PROP_VOLTAGE_NOW, &val1);
	if (ret)
		return ret;
	pdpm->cp.vbat_volt = val1 / 1000;

	ret = usbpd_get_bms_prop(pdpm, POWER_SUPPLY_PROP_TEMP, &val1);
	if (ret)
		return ret;
	pdpm->cp.batt_temp = val1;

	ret = usbpd_get_bms_prop(pdpm, POWER_SUPPLY_PROP_CAPACITY, &val1);
	if (ret)
		return ret;
	pdpm->soc = val1;

	if (usbpd_get_bms_prop(pdpm, POWER_SUPPLY_PROP_CYCLE_COUNT, &val1))
		val1 = INT_MAX;
	pdpm->cycles = val1;

	return 0;
}

static int usbpd_pm_pps_curr_cap(struct usbpd_pm *pdpm)
{
	int cap = min(pdpm->cfg->pps_curr_max_ma, pdpm->apdo_max_curr);

	if (pdpm->cable_limited || fc_cable_r_max_mohm <= 0 ||
	    !pdpm->cable_r_known)
		cap = min(cap, FC_PPS_CURR_SAFE_MA);

	return cap;
}

/* Cable resistance, needed below the limit to go above 3 A */
static void usbpd_pm_check_cable(struct usbpd_pm *pdpm)
{
	int ibus = pdpm->cp.ibus_curr + pdpm->cp_sec.ibus_curr;
	/* the status read happened with the last request applied */
	int drop = pdpm->request_voltage_old - pdpm->cp.vbus_volt;
	int i1, i2, d1, d2, r, w;

	if (pdpm->cfg->pps_curr_max_ma <= FC_PPS_CURR_SAFE_MA ||
	    ibus < FC_CABLE_R_IBUS_MIN_MA ||
	    (ibus >= FC_CABLE_R_LOW_MAX_MA && ibus < FC_CABLE_R_HIGH_MIN_MA))
		return;

	w = ibus >= FC_CABLE_R_HIGH_MIN_MA;
	if (pdpm->cable[w].n >= FC_CABLE_R_SAMPLES_MAX)
		return;
	pdpm->cable[w].n++;
	pdpm->cable[w].ibus += ibus;
	pdpm->cable[w].drop += drop;
	fc_dbg("cable sample %d mA drop %d mV\n", ibus, drop);

	if (pdpm->cable[0].n < FC_CABLE_R_SAMPLES_MIN ||
	    pdpm->cable[1].n < FC_CABLE_R_SAMPLES_MIN)
		return;

	i1 = pdpm->cable[0].ibus / pdpm->cable[0].n;
	i2 = pdpm->cable[1].ibus / pdpm->cable[1].n;
	d1 = pdpm->cable[0].drop / pdpm->cable[0].n;
	d2 = pdpm->cable[1].drop / pdpm->cable[1].n;
	if (i2 - i1 < FC_CABLE_R_DELTA_MIN_MA)
		return;

	/*
	 * The source offset (up to 5 % of the request) only cancels at a
	 * constant request: the request moves by a few hundred mV between the
	 * windows, which leaves at most ~20 mOhm of error, accepted.
	 */
	r = (d2 - d1) * 1000 / (i2 - i1);
	fc_cable_r_mohm = r;
	if (r < 0)
		return;

	if (!pdpm->cable_r_known) {
		pr_info("cable R %d mohm (slope over %d..%d mA)\n", r, i1, i2);
		pdpm->cable_r_known = true;
	}

	if (!pdpm->cable_limited && fc_cable_r_max_mohm > 0 &&
	    r > fc_cable_r_max_mohm) {
		pr_notice("cable R %d mohm above %d, 3 A until unplug\n",
			  r, fc_cable_r_max_mohm);
		pdpm->cable_limited = true;
	}
}

static int usbpd_pm_pps_volt_cap(struct usbpd_pm *pdpm)
{
	return min(FC_PPS_VOLT_MAX_MV, pdpm->apdo_max_volt);
}

/* Thermal level and charging control limit */
static int usbpd_pm_cap_ma(struct usbpd_pm *pdpm)
{
	return min(pdpm->cfg->therm[pdpm->therm_level], pdpm->user_ua / 1000);
}

/* Battery current the policy may ask for right now */
static int usbpd_pm_ibat_limit(struct usbpd_pm *pdpm)
{
	const struct fc_cfg *cfg = pdpm->cfg;
	int vbat = pdpm->cp.vbat_volt;
	int temp = pdpm->cp.batt_temp;
	int lim;

	if (!fc_enable || temp < FC_TEMP_MIN || temp >= FC_TEMP_MAX)
		return 0;

	lim = fc_step_ma(cfg->cc, vbat);
	/* unknown cycle count: assume an aged battery */
	if (lim == cfg->cc[0].ma && pdpm->cycles > FC_AGED_CYCLES &&
	    vbat >= cfg->aged_mv)
		lim = cfg->cc[1].ma;

	if (temp < FC_TEMP_COLD)
		lim = min(lim, cfg->cold_ma);
	else if (temp < FC_TEMP_COOL)
		lim = min(lim, cfg->cool_ma);

	lim = min(lim, usbpd_pm_cap_ma(pdpm));
	lim = min(lim, usbpd_pm_pps_curr_cap(pdpm) * 2 * 95 / 100);

	return min(lim, cfg->ibat_max_ma);
}

static int usbpd_pm_request(struct usbpd_pm *pdpm, bool force)
{
	int ret;

	pdpm->request_voltage = clamp(pdpm->request_voltage,
				      pdpm->apdo_min_volt,
				      usbpd_pm_pps_volt_cap(pdpm));
	pdpm->request_current = min(pdpm->request_current,
				    usbpd_pm_pps_curr_cap(pdpm));

	if (!force && pdpm->request_voltage == pdpm->request_voltage_old &&
	    pdpm->request_current == pdpm->request_current_old &&
	    time_before(jiffies, pdpm->last_request +
				 msecs_to_jiffies(FC_KEEPALIVE_MS)))
		return 0;

	ret = usbpd_select_pdo(pdpm, pdpm->request_voltage,
			       pdpm->request_current);
	if (ret)
		return ret;

	pdpm->request_voltage_old = pdpm->request_voltage;
	pdpm->request_current_old = pdpm->request_current;
	pdpm->last_request = jiffies;

	return 0;
}

#define TAPER_TIMEOUT	FC_TAPER_LOOPS
static int usbpd_pm_fc2_charge_algo(struct usbpd_pm *pdpm)
{
	int vbat = pdpm->cp.vbat_volt;
	int vbat_drop = FC_VBAT_MISMATCH_MV +
			max(pdpm->cp.ibat_curr, 0) * FC_VBAT_PATH_MOHM / 1000;
	int ibat_trip = min(pdpm->cfg->ibat_max_ma, usbpd_pm_pps_curr_cap(pdpm) * 2) +
			FC_IBAT_TRIP_MARGIN_MA;
	int vbat_cv, ibat_lim, ibus_total, steps;
	int pps_online = TCPM_PSY_OFFLINE;

	usbpd_pps_get_prop(pdpm, POWER_SUPPLY_PROP_ONLINE, &pps_online);
	if (pps_online != TCPM_PSY_PROG_ONLINE) {
		pr_notice("PPS contract lost\n");
		return PM_ALGO_RET_PPS_LOST;
	}

	if (usbpd_pm_cp_fault(&pdpm->cp) || usbpd_pm_cp_fault(&pdpm->cp_sec)) {
		pr_notice("pump fault\n");
		return PM_ALGO_RET_OTHER_FAULT;
	}

	if (!pdpm->cp.charge_enabled ||
	    (!pdpm->cp_sec.charge_enabled && !pdpm->cp_sec_stopped)) {
		pr_notice("pump stopped: master %d slave %d\n",
			  pdpm->cp.charge_enabled, pdpm->cp_sec.charge_enabled);
		return PM_ALGO_RET_CHG_DISABLED;
	}

	if (abs(pdpm->cp.vbat_volt - pdpm->cp.vbat_cp) > vbat_drop) {
		pr_notice("vbat mismatch: gauge %d pump %d\n",
			  pdpm->cp.vbat_volt, pdpm->cp.vbat_cp);
		return PM_ALGO_RET_OTHER_FAULT;
	}

	if (pdpm->cp.ibus_curr > FC_IBUS_PUMP_TRIP_MA ||
	    pdpm->cp_sec.ibus_curr > FC_IBUS_PUMP_TRIP_MA ||
	    pdpm->cp.vbus_volt > FC_PPS_VOLT_MAX_MV + FC_VBUS_TRIP_MARGIN_MV ||
	    pdpm->cp.ibat_curr > ibat_trip) {
		pr_notice("out of range: vbus %d ibus %d/%d ibat %d\n",
			  pdpm->cp.vbus_volt, pdpm->cp.ibus_curr,
			  pdpm->cp_sec.ibus_curr, pdpm->cp.ibat_curr);
		return PM_ALGO_RET_OTHER_FAULT;
	}

	if (vbat >= pdpm->cfg->vbat_max_mv ||
	    pdpm->cp.vbat_cp >= pdpm->cfg->vbat_cp_max_mv) {
		pr_notice("vbat %d/%d reached the float voltage\n", vbat,
			  pdpm->cp.vbat_cp);
		return PM_ALGO_RET_TAPER_DONE;
	}

	ibat_lim = usbpd_pm_ibat_limit(pdpm);
	if (ibat_lim < pdpm->cfg->taper_ma) {
		pr_notice("limited to %d mA, leaving\n", ibat_lim);
		return PM_ALGO_RET_THERM_FAULT;
	}

	vbat_cv = pdpm->cp.batt_temp < FC_TEMP_COOL ?
		  FC_VBAT_CV_COLD_MV : pdpm->cfg->vbat_cv_mv;

	if (vbat > vbat_cv - 50 && pdpm->cp.ibat_curr < pdpm->cfg->taper_ma) {
		if (fc2_taper_timer++ > TAPER_TIMEOUT) {
			pr_notice("charge pump taper charging done\n");
			fc2_taper_timer = 0;
			return PM_ALGO_RET_TAPER_DONE;
		}
	} else {
		fc2_taper_timer = 0;
	}

	/* ramp the target up, follow any decrease immediately */
	pdpm->ibat_target = min(ibat_lim, pdpm->ibat_target + FC_IBAT_RAMP_MA);

	/* battery current loop */
	if (pdpm->cp.ibat_curr > pdpm->ibat_target + 50)
		steps = -1;
	else if (pdpm->cp.ibat_curr > pdpm->ibat_target - 100)
		steps = 0;
	else
		steps = 1;

	/* battery voltage loop */
	if (vbat > vbat_cv)
		steps = -1;
	else if (vbat > vbat_cv - 7)
		steps = min(steps, 0);

	/* bus current loop: PPS request and per pump limit */
	ibus_total = pdpm->cp.ibus_curr + pdpm->cp_sec.ibus_curr;
	if (ibus_total > pdpm->request_current + 100 ||
	    pdpm->cp.ibus_curr > FC_IBUS_PUMP_MAX_MA ||
	    pdpm->cp_sec.ibus_curr > FC_IBUS_PUMP_MAX_MA)
		steps = -1;
	else if (ibus_total > pdpm->request_current - 50)
		steps = min(steps, 0);

	/* pump alarms: back off faster */
	if (usbpd_pm_cp_alarm(&pdpm->cp) || usbpd_pm_cp_alarm(&pdpm->cp_sec))
		steps = -5;

	pdpm->request_voltage += steps * FC_VBUS_STEP_MV;
	pdpm->request_current = min(pdpm->request_current + FC_PPS_CURR_STEP_MA,
				    usbpd_pm_pps_curr_cap(pdpm));

	fc_dbg("vbus %d ibus %d+%d vbat %d/%d ibat %d target %d lim %d temp %d steps %d req %dmV %dmA\n",
	       pdpm->cp.vbus_volt, pdpm->cp.ibus_curr, pdpm->cp_sec.ibus_curr,
	       pdpm->cp.vbat_volt, pdpm->cp.vbat_cp, pdpm->cp.ibat_curr,
	       pdpm->ibat_target, ibat_lim, pdpm->cp.batt_temp, steps,
	       pdpm->request_voltage, pdpm->request_current);

	return PM_ALGO_RET_OK;
}

static const unsigned char *pm_str[] = {
    "PD_PM_STATE_ENTRY",
    "PD_PM_STATE_FC2_ENTRY",
    "PD_PM_STATE_FC2_ENTRY_1",
    "PD_PM_STATE_FC2_ENTRY_2",
    "PD_PM_STATE_FC2_ENTRY_3",
    "PD_PM_STATE_FC2_TUNE",
    "PD_PM_STATE_FC2_EXIT",
};

static void usbpd_pm_move_state(struct usbpd_pm *pdpm, enum pm_state state)
{
	pr_info("state change:%s -> %s\n", pm_str[pdpm->state], pm_str[state]);
	pdpm->state = state;
	if (pdpm->fc_psy)
		power_supply_changed(pdpm->fc_psy);
}

/* pumps off, fixed PDO, switching charger back: today's 5 V path */
static void usbpd_pm_stop(struct usbpd_pm *pdpm)
{
	usbpd_pm_enable_cp_sec(pdpm, false);
	usbpd_pm_enable_cp(pdpm, false);
	usbpd_pm_check_cp_sec_enabled(pdpm);
	usbpd_pm_check_cp_enabled(pdpm);

	usbpd_pps_enable_charging(pdpm, false, 5000, 3000);

	usbpd_pm_enable_sw(pdpm, true);

	pdpm->request_voltage_old = 0;
	pdpm->request_current_old = 0;
	pdpm->cp_sec_stopped = false;
	pdpm->ibat_target = 0;
	if (pdpm->awake) {
		pm_relax(pdpm->dev);
		pdpm->awake = false;
	}
}

static bool usbpd_pm_can_start(struct usbpd_pm *pdpm)
{
	int vbat = pdpm->cp.vbat_volt;
	int vbat_cv = pdpm->cp.batt_temp < FC_TEMP_COOL ?
		      FC_VBAT_CV_COLD_MV : pdpm->cfg->vbat_cv_mv;

	if (!fc_enable)
		return false;
	if (vbat < FC_VBAT_MIN_MV || vbat > vbat_cv - 100)
		return false;
	if (pdpm->cp.batt_temp < FC_TEMP_MIN ||
	    pdpm->cp.batt_temp >= FC_TEMP_START_MAX)
		return false;
	if (pdpm->soc >= FC_SOC_MAX)
		return false;

	return usbpd_pm_cap_ma(pdpm) >= pdpm->cfg->taper_ma;
}

/* the pumps only start if their battery reading backs the gauge */
static bool usbpd_pm_vbat_agree(struct usbpd_pm *pdpm)
{
	if (abs(pdpm->cp.vbat_volt - pdpm->cp.vbat_cp) < FC_VBAT_ENTRY_MISMATCH_MV)
		return true;

	pr_notice("vbat mismatch: gauge %d pump %d\n", pdpm->cp.vbat_volt,
		  pdpm->cp.vbat_cp);
	return false;
}

/* TCPM busy (soft reset, Wait, Sink TX No Go): retry, attempts bound it */
static void usbpd_pm_pps_fail(struct usbpd_pm *pdpm, int ret)
{
	if (ret != -EAGAIN && ret != -ETIMEDOUT)
		pdpm->fault_latched = true;
	usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
}

static int usbpd_pm_sm(struct usbpd_pm *pdpm)
{
	int ret;

	if (pdpm->state != PD_PM_STATE_ENTRY &&
	    pdpm->state != PD_PM_STATE_FC2_EXIT && pdpm->status_err) {
		if (pdpm->status_err_cnt < FC_STATUS_ERRS) {
			fc_dbg("status read failed (%d), holding\n",
			       pdpm->status_err);
			return 0;
		}
		pr_notice("status read failed (%d)\n", pdpm->status_err);
		pdpm->fault_latched = true;
		usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
	}

	switch (pdpm->state) {
	case PD_PM_STATE_ENTRY:
		if (pdpm->fault_latched || pdpm->attempts >= FC_MAX_ATTEMPTS)
			return 1;
		if (pdpm->status_err) {
			fc_dbg("status read failed (%d), waiting\n", pdpm->status_err);
			break;
		}
		if (pdpm->cp.charge_enabled || pdpm->cp_sec.charge_enabled) {
			pr_notice("pump on while idle, stopping it\n");
			usbpd_pm_stop(pdpm);
			break;
		}
		if (!usbpd_pm_can_start(pdpm)) {
			fc_dbg("waiting: vbat %d temp %d soc %d level %d\n",
			       pdpm->cp.vbat_volt, pdpm->cp.batt_temp, pdpm->soc,
			       pdpm->therm_level);
			break;
		}
		pdpm->attempts++;
		if (!pdpm->awake) {
			pm_stay_awake(pdpm->dev);
			pdpm->awake = true;
		}
		usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_ENTRY);
		break;

	case PD_PM_STATE_FC2_ENTRY:
		/* re-init the pumps, they come back disabled */
		ret = usbpd_set_iio_channel(pdpm, CP_MASTER, CHARGE_PUMP_PRESENT, true);
		if (!ret && pdpm->cfg->dual)
			ret = usbpd_set_iio_channel(pdpm, CP_SLAVE, CHARGE_PUMP_PRESENT, true);
		if (ret) {
			pr_notice("pump init failed (%d)\n", ret);
			pdpm->fault_latched = true;
			usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
			break;
		}
		/* the switching charger goes to HiZ, the pumps carry it all */
		if (usbpd_pm_enable_sw(pdpm, false)) {
			pdpm->fault_latched = true;
			usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
			break;
		}
		usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_ENTRY_1);
		break;

	case PD_PM_STATE_FC2_ENTRY_1:
		ret = usbpd_get_pps_status(pdpm);
		if (ret) {
			usbpd_pm_pps_fail(pdpm, ret);
			break;
		}
		pdpm->request_voltage = min(pdpm->cp.vbat_volt * 2 + FC_VBUS_INIT_UP_MV,
					    FC_PPS_VOLT_MAX_MV);
		pdpm->request_current = min(FC_PPS_CURR_START_MA,
					    usbpd_pm_pps_curr_cap(pdpm));
		/* not clamped to the APDO TCPM picked for 5 V: it may change */
		ret = usbpd_select_pdo(pdpm, pdpm->request_voltage,
				       pdpm->request_current);
		pdpm->request_voltage_old = pdpm->request_voltage;
		pdpm->request_current_old = pdpm->request_current;
		pdpm->last_request = jiffies;
		if (ret) {
			usbpd_pm_pps_fail(pdpm, ret);
			break;
		}
		/* the APDO serving the request decides if the charger fits */
		if (pdpm->apdo_max_volt < FC_APDO_VOLT_MIN_MV ||
		    pdpm->apdo_max_curr < FC_APDO_CURR_MIN_MA) {
			pr_notice("PPS not usable: apdo %d mV %d mA\n",
				  pdpm->apdo_max_volt, pdpm->apdo_max_curr);
			pdpm->fault_latched = true;
			usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
			break;
		}
		pdpm->tune_retry = 0;
		usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_ENTRY_2);
		break;

	case PD_PM_STATE_FC2_ENTRY_2:
		if (!usbpd_pm_vbat_agree(pdpm)) {
			pdpm->fault_latched = true;
			usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
			break;
		}
		if (pdpm->cp.vbus_error_low ||
		    pdpm->cp.vbus_volt < pdpm->cp.vbat_volt * 207 / 100) {
			pdpm->request_voltage += FC_VBUS_STEP_MV;
		} else if (pdpm->cp.vbus_error_high ||
			   pdpm->cp.vbus_volt > pdpm->cp.vbat_volt * 230 / 100) {
			pdpm->request_voltage -= FC_VBUS_STEP_MV;
		} else {
			pr_info("adapter volt tune ok, retry %d times\n",
				pdpm->tune_retry);
			pdpm->tune_retry = 0;
			usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_ENTRY_3);
			break;
		}
		if (++pdpm->tune_retry > FC_TUNE_RETRIES) {
			pr_notice("failed to tune adapter volt\n");
			pdpm->fault_latched = true;
			usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
			break;
		}
		ret = usbpd_pm_request(pdpm, false);
		if (ret)
			usbpd_pm_pps_fail(pdpm, ret);
		break;

	case PD_PM_STATE_FC2_ENTRY_3:
		if (!usbpd_pm_vbat_agree(pdpm)) {
			pdpm->fault_latched = true;
			usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
			break;
		}
		ret = usbpd_pm_request(pdpm, false);
		if (ret) {
			usbpd_pm_pps_fail(pdpm, ret);
			break;
		}
		usbpd_pm_enable_cp(pdpm, true);
		usbpd_pm_enable_cp_sec(pdpm, true);
		usbpd_pm_check_cp_enabled(pdpm);
		usbpd_pm_check_cp_sec_enabled(pdpm);
		if (pdpm->cp.charge_enabled &&
		    (pdpm->cp_sec.charge_enabled || !pdpm->cfg->dual)) {
			pdpm->ibat_target = FC_IBAT_START_MA;
			pdpm->cp_sec_stopped = !pdpm->cfg->dual;
			fc2_taper_timer = 0;
			pdpm->attempts = 0;
			usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_TUNE);
		} else if (++pdpm->tune_retry > FC_ENABLE_RETRIES) {
			pr_notice("pumps did not start: master %d slave %d\n",
				  pdpm->cp.charge_enabled,
				  pdpm->cp_sec.charge_enabled);
			pdpm->fault_latched = true;
			usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
		}
		break;

	case PD_PM_STATE_FC2_TUNE:
		usbpd_pm_check_cable(pdpm);
		/* the cap dropped under load: restart the pumps from a low current */
		if (pdpm->request_current_old > usbpd_pm_pps_curr_cap(pdpm)) {
			pr_notice("PPS cap now %d mA, restarting\n",
				  usbpd_pm_pps_curr_cap(pdpm));
			usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
			break;
		}

		ret = usbpd_pm_fc2_charge_algo(pdpm);
		if (ret == PM_ALGO_RET_OTHER_FAULT || ret == PM_ALGO_RET_CHG_DISABLED) {
			pdpm->fault_latched = true;
			usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
			break;
		} else if (ret != PM_ALGO_RET_OK) {
			usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
			break;
		}

		ret = usbpd_pm_request(pdpm, false);
		if (ret) {
			usbpd_pm_pps_fail(pdpm, ret);
			break;
		}

		/* stop the second pump when either bus current is low in CV */
		if (pdpm->cp_sec.charge_enabled &&
		    pdpm->cp.vbat_volt > FC_VBAT_CV_COLD_MV - 50 &&
		    (pdpm->cp.ibus_curr < FC_IBUS_SEC_STOP_MA ||
		     pdpm->cp_sec.ibus_curr < FC_IBUS_SEC_STOP_MA)) {
			pr_info("second cp is disabled due to low ibus\n");
			usbpd_pm_enable_cp_sec(pdpm, false);
			usbpd_pm_check_cp_sec_enabled(pdpm);
			pdpm->cp_sec_stopped = true;
		}
		break;

	case PD_PM_STATE_FC2_EXIT:
		usbpd_pm_stop(pdpm);
		usbpd_pm_move_state(pdpm, PD_PM_STATE_ENTRY);
		if (pdpm->fault_latched)
			pr_notice("fast charging stopped until unplug\n");
		break;
	}

	return 0;
}

static void usbpd_pm_workfunc(struct work_struct *work)
{
	struct usbpd_pm *pdpm = container_of(work, struct usbpd_pm, pm_work.work);
	int err;

	if (!pdpm->pd_active)
		return;

	err = usbpd_update_bms(pdpm);
	if (!err)
		err = usbpd_pm_update_cp_status(pdpm);
	if (!err)
		err = usbpd_pm_update_cp_sec_status(pdpm);
	pdpm->status_err = err;
	pdpm->status_err_cnt = err ? pdpm->status_err_cnt + 1 : 0;

	if (usbpd_pm_sm(pdpm))
		return;

	queue_delayed_work(pdpm->wq, &pdpm->pm_work,
			   msecs_to_jiffies(pdpm->state == PD_PM_STATE_ENTRY ?
					    FC_IDLE_LOOP_MS : FC_LOOP_MS));
}

static void usbpd_pm_disconnect(struct usbpd_pm *pdpm)
{
	cancel_delayed_work(&pdpm->pm_work);
	usbpd_pm_stop(pdpm);

	pdpm->pps_supported = false;
	usbpd_pm_move_state(pdpm, PD_PM_STATE_ENTRY);
}

static void usbpd_pd_contact(struct usbpd_pm *pdpm, bool connected)
{
	pdpm->pd_active = connected;
	pr_info("pd_active %d\n", pdpm->pd_active);
	if (connected) {
		usbpd_pm_check_sw_enabled(pdpm);
		queue_delayed_work(pdpm->wq, &pdpm->pm_work, 0);
	} else {
		usbpd_pm_disconnect(pdpm);
	}
}

/* Pick the pump variant fitted on this unit, all its pumps must be there */
static bool usbpd_pm_check_pumps(struct usbpd_pm *pdpm)
{
	bool dual = pdpm->cfg->dual;

	if (pdpm->pumps_ok)
		return true;

	if (is_cp_chan_valid(pdpm, 0) &&
	    (!dual || is_cp_psy_chan_valid(pdpm, 0))) {
		pdpm->isln8000flg = false;
		pdpm->pumps_ok = true;
		pr_info("SC8551 charge pumps\n");
	} else if (is_cp_chan_valid(pdpm, IIO_SECOND_CHANNEL_OFFSET) &&
		   (!dual || is_cp_psy_chan_valid(pdpm, IIO_SECOND_CHANNEL_OFFSET))) {
		pdpm->isln8000flg = true;
		pdpm->pumps_ok = true;
		pr_info("LN8000 charge pumps\n");
	}

	return pdpm->pumps_ok;
}

static void usb_psy_change_work(struct work_struct *work)
{
	struct usbpd_pm *pdpm = container_of(work,
				struct usbpd_pm, usb_psy_change_work);
	bool want;

	/*
	 * linux,skip-reset keeps EN_HIZ across a reboot: never leave the
	 * switching charger parked by a previous run.
	 */
	if (!pdpm->sw_checked && !pdpm->pd_active &&
	    !usbpd_pm_enable_sw(pdpm, true))
		pdpm->sw_checked = true;

	usbpd_check_tcpc(pdpm);
	mod_delayed_work(pdpm->wq, &pdpm->sw_work, 0);
	if (!pdpm->pps_psy || !usbpd_pm_check_pumps(pdpm))
		return;

	usbpd_update_pps_state(pdpm);
	want = pdpm->is_pps_en_unlock && fc_enable;

	if (!pdpm->pd_active && want)
		usbpd_pd_contact(pdpm, true);
	else if (pdpm->pd_active && !want)
		usbpd_pd_contact(pdpm, false);
}

static int usbpd_psy_notifier_cb(struct notifier_block *nb,
			unsigned long event, void *data)
{
	struct usbpd_pm *pdpm = container_of(nb, struct usbpd_pm, nb);
	struct power_supply *psy = data;

	/* atomic notifier: everything else happens in the work */
	if (event != PSY_EVENT_PROP_CHANGED || pdpm->shutdown_flag)
		return NOTIFY_OK;

	if (pdpm->pps_psy && psy != pdpm->pps_psy)
		return NOTIFY_OK;

	queue_work(pdpm->wq, &pdpm->usb_psy_change_work);

	return NOTIFY_OK;
}

static int fc_enable_set(const char *val, const struct kernel_param *kp)
{
	int ret = param_set_bool(val, kp);

	if (!ret && __pdpm && __pdpm->wq)
		queue_work(__pdpm->wq, &__pdpm->usb_psy_change_work);

	return ret;
}

static const struct kernel_param_ops fc_enable_ops = {
	.set = fc_enable_set,
	.get = param_get_bool,
};
module_param_cb(enable, &fc_enable_ops, &fc_enable, 0644);
MODULE_PARM_DESC(enable, "Allow charge pump charging");

/*
 * Switching charger: stock JEITA current, thermal level and charging control
 * limit, float voltage down to 4.1 V when hot.  Runs while a charger is
 * attached, whatever the pumps do (the switcher is in HiZ while they run).
 */
static void usbpd_sw_workfunc(struct work_struct *work)
{
	struct usbpd_pm *pdpm = container_of(work, struct usbpd_pm,
					     sw_work.work);
	int online = TCPM_PSY_OFFLINE, temp, ma, fv;

	if (pdpm->pps_psy &&
	    (usbpd_pps_get_prop(pdpm, POWER_SUPPLY_PROP_ONLINE, &online) ||
	     online == TCPM_PSY_OFFLINE)) {
		pdpm->sw_ma = -1;
		pdpm->sw_fv = -1;
		return;
	}

	/* retry a failed HiZ exit: the pumps are off outside their states */
	if (pdpm->state == PD_PM_STATE_ENTRY && !pdpm->sw.charge_enabled)
		usbpd_pm_enable_sw(pdpm, true);

	if (usbpd_get_bms_prop(pdpm, POWER_SUPPLY_PROP_TEMP, &temp))
		goto again;

	if (temp >= SW_HOT_TEMP)
		pdpm->sw_hot = true;
	else if (temp < SW_HOT_CLR_TEMP)
		pdpm->sw_hot = false;

	ma = min(fc_step_ma(pdpm->cfg->jeita, temp), usbpd_pm_cap_ma(pdpm));
	if (ma != pdpm->sw_ma &&
	    !usbpd_set_main_prop(pdpm, POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT,
				 ma * 1000)) {
		pr_info("switching charger %d mA (temp %d level %d)\n", ma, temp,
			pdpm->therm_level);
		pdpm->sw_ma = ma;
	}

	if (pdpm->sw_hot)
		fv = SW_HOT_FV_UV;
	else if (usbpd_get_main_prop(pdpm,
			POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE_MAX, &fv))
		goto again;
	if (fv != pdpm->sw_fv &&
	    !usbpd_set_main_prop(pdpm, POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE,
				 fv))
		pdpm->sw_fv = fv;

again:
	queue_delayed_work(pdpm->wq, &pdpm->sw_work,
			   msecs_to_jiffies(SW_LOOP_MS));
}

static enum power_supply_property usbpd_fc_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT_MAX,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT,
	/* from the gauge, for mi_thermald */
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
};

static int usbpd_fc_get_prop(struct power_supply *psy,
			     enum power_supply_property psp,
			     union power_supply_propval *val)
{
	struct usbpd_pm *pdpm = power_supply_get_drvdata(psy);

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = pdpm->state == PD_PM_STATE_FC2_TUNE;
		break;
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT:
		val->intval = pdpm->therm_level;
		break;
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT_MAX:
		val->intval = pdpm->cfg->therm_n - 1;
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
		val->intval = pdpm->user_ua;
		break;
	case POWER_SUPPLY_PROP_CAPACITY:
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		return usbpd_get_bms_prop(pdpm, psp, &val->intval);
	default:
		return -EINVAL;
	}

	return 0;
}

static int usbpd_fc_set_prop(struct power_supply *psy,
			     enum power_supply_property psp,
			     const union power_supply_propval *val)
{
	struct usbpd_pm *pdpm = power_supply_get_drvdata(psy);

	switch (psp) {
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT:
		if (val->intval < 0 || val->intval >= pdpm->cfg->therm_n)
			return -EINVAL;
		pdpm->therm_level = val->intval;
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
		if (val->intval < 0)
			return -EINVAL;
		pdpm->user_ua = val->intval;
		break;
	default:
		return -EINVAL;
	}

	mod_delayed_work(pdpm->wq, &pdpm->sw_work, 0);

	return 0;
}

static int usbpd_fc_prop_writeable(struct power_supply *psy,
				   enum power_supply_property psp)
{
	return psp == POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT ||
	       psp == POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT;
}

/* mi_thermald drives the "battery" cooling device with the stock levels */
static int usbpd_cdev_get_max_state(struct thermal_cooling_device *cdev,
				    unsigned long *state)
{
	struct usbpd_pm *pdpm = cdev->devdata;

	*state = pdpm->cfg->therm_n - 1;

	return 0;
}

static int usbpd_cdev_get_cur_state(struct thermal_cooling_device *cdev,
				    unsigned long *state)
{
	struct usbpd_pm *pdpm = cdev->devdata;

	*state = pdpm->therm_level;

	return 0;
}

static int usbpd_cdev_set_cur_state(struct thermal_cooling_device *cdev,
				    unsigned long state)
{
	struct usbpd_pm *pdpm = cdev->devdata;
	union power_supply_propval val = { .intval = state };

	return power_supply_set_property(pdpm->fc_psy,
			POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT, &val);
}

static const struct thermal_cooling_device_ops usbpd_cdev_ops = {
	.get_max_state = usbpd_cdev_get_max_state,
	.get_cur_state = usbpd_cdev_get_cur_state,
	.set_cur_state = usbpd_cdev_set_cur_state,
};

static const struct power_supply_desc usbpd_fc_desc = {
	.name = "battery",
	.type = POWER_SUPPLY_TYPE_UNKNOWN,
	.properties = usbpd_fc_props,
	.num_properties = ARRAY_SIZE(usbpd_fc_props),
	.get_property = usbpd_fc_get_prop,
	.set_property = usbpd_fc_set_prop,
	.property_is_writeable = usbpd_fc_prop_writeable,
};

static int  usbpd_iio_init(struct usbpd_pm *pdpm)
{
	pdpm->shutdown_flag = false;
	pdpm->isln8000flg = false;
	/*
	 * Only one pump variant is fitted: keep the channels in a child node
	 * so fw_devlink doesn't wait for the absent one.
	 */
	pdpm->pumps = device_get_named_child_node(pdpm->dev, "charge-pumps");
	if (!pdpm->pumps)
		return -ENODEV;
	pdpm->cp_iio = devm_kcalloc(pdpm->dev,
		ARRAY_SIZE(cp_iio_chan_name), sizeof(*pdpm->cp_iio), GFP_KERNEL);
	if (!pdpm->cp_iio)
		return -ENOMEM;
	pdpm->cp_sec_iio = devm_kcalloc(pdpm->dev,
		ARRAY_SIZE(cp_sec_iio_chan_name), sizeof(*pdpm->cp_sec_iio), GFP_KERNEL);
	if (!pdpm->cp_sec_iio)
		return -ENOMEM;
	return 0;
}

static int usbpd_pm_probe(struct platform_device *pdev)
{
	struct power_supply_config psy_cfg = {};
	struct thermal_cooling_device *cdev;
	struct usbpd_pm *pdpm;
	int ret;

	if (!pdev->dev.of_node)
		return -ENODEV;

	pdpm = devm_kzalloc(&pdev->dev, sizeof(struct usbpd_pm), GFP_KERNEL);
	if (!pdpm)
		return -ENOMEM;

	pdpm->dev = &pdev->dev;
	pdpm->pdev = pdev;
	pdpm->cfg = of_device_get_match_data(&pdev->dev);
	pdpm->user_ua = INT_MAX;
	pdpm->sw_ma = -1;
	pdpm->sw_fv = -1;
	platform_set_drvdata(pdev, pdpm);

	ret = usbpd_iio_init(pdpm);
	if (ret)
		return ret;

	pdpm->wq = alloc_ordered_workqueue("cp_manager", 0);
	if (!pdpm->wq)
		return -ENOMEM;

	INIT_WORK(&pdpm->usb_psy_change_work, usb_psy_change_work);
	INIT_DELAYED_WORK(&pdpm->pm_work, usbpd_pm_workfunc);
	INIT_DELAYED_WORK(&pdpm->sw_work, usbpd_sw_workfunc);
	device_init_wakeup(pdpm->dev, true);

	psy_cfg.drv_data = pdpm;
	psy_cfg.of_node = pdev->dev.of_node;
	pdpm->fc_psy = devm_power_supply_register(pdpm->dev, &usbpd_fc_desc,
						  &psy_cfg);
	if (IS_ERR(pdpm->fc_psy)) {
		ret = PTR_ERR(pdpm->fc_psy);
		destroy_workqueue(pdpm->wq);
		return ret;
	}

	cdev = devm_thermal_of_cooling_device_register(pdpm->dev, NULL,
			"battery", pdpm, &usbpd_cdev_ops);
	if (IS_ERR(cdev))
		dev_warn(pdpm->dev, "no cooling device: %ld\n", PTR_ERR(cdev));

	__pdpm = pdpm;

	pdpm->nb.notifier_call = usbpd_psy_notifier_cb;
	power_supply_reg_notifier(&pdpm->nb);
	queue_work(pdpm->wq, &pdpm->usb_psy_change_work);

	return 0;
}

static void usbpd_pm_teardown(struct usbpd_pm *pdpm)
{
	power_supply_unreg_notifier(&pdpm->nb);
	cancel_work_sync(&pdpm->usb_psy_change_work);
	cancel_delayed_work_sync(&pdpm->pm_work);
	cancel_delayed_work_sync(&pdpm->sw_work);
	if (pdpm->pd_active)
		usbpd_pm_stop(pdpm);
	pdpm->pd_active = false;
	pdpm->shutdown_flag = true;
}

static int usbpd_pm_remove(struct platform_device *pdev)
{
	struct usbpd_pm *pdpm = platform_get_drvdata(pdev);

	usbpd_pm_teardown(pdpm);
	__pdpm = NULL;
	destroy_workqueue(pdpm->wq);
	if (pdpm->pps_psy)
		power_supply_put(pdpm->pps_psy);
	if (pdpm->sw_psy)
		power_supply_put(pdpm->sw_psy);
	if (pdpm->bms_psy)
		power_supply_put(pdpm->bms_psy);
	fwnode_handle_put(pdpm->pumps);

	return 0;
}

static void usbpd_pm_shutdown(struct platform_device *pdev)
{
	struct usbpd_pm *pdpm = platform_get_drvdata(pdev);

	if (pdpm)
		usbpd_pm_teardown(pdpm);
}

static const struct of_device_id usbpd_pm_dt_match[] = {
	{ .compatible = "xiaomi,veux-cp-manager", .data = &veux_cfg },
	{ .compatible = "xiaomi,gemstone-cp-manager", .data = &gemstone_cfg },
	{},
};

static struct platform_driver usbpd_pm_driver = {
	.driver = {
		.owner = THIS_MODULE,
		.name = "cp_manager",
		.of_match_table = usbpd_pm_dt_match,
	},
	.probe = usbpd_pm_probe,
	.remove = usbpd_pm_remove,
	.shutdown = usbpd_pm_shutdown,
};

static int __init usbpd_pm_init(void)
{
	return platform_driver_register(&usbpd_pm_driver);
};

static void __exit usbpd_pm_exit(void)
{
	platform_driver_unregister(&usbpd_pm_driver);
}

module_init(usbpd_pm_init);
module_exit(usbpd_pm_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("PPM");
MODULE_DESCRIPTION("pd_policy_manager");
MODULE_VERSION("1.0.0");