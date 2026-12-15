
/**
 ***********************************************************************************************************************
 * @file    app_bms.c
 * @brief   BMS 应用层管理，实现电池采样、充放电电流估算、状态判断及 SOC/SOH 更新
 * @author  Leo Chen
 * @version 1.0.0
 * @date    2026-10-21
 ***********************************************************************************************************************
 * @copyright Copyright (c) 1999-2025 ShenZhen H&T Control Technology Co., Ltd. All rights reserved.
 ***********************************************************************************************************************
 */

/* Includes ----------------------------------------------------------------------------------------------------------*/

#include "app_bms.h"
#include "bms.h"
#include "app_system.h"
#include "param.h"
#include "fan_protocol.h"
#include <float.h>
#include "sleep.h"

/* Variables ---------------------------------------------------------------------------------------------------------*/

/**
 * @brief BMS 全局电池运行数据
 * @note  保存电池实时采样数据、充放电状态、负载电流、
 *        SOC/SOH 信息及电池配置参数。
 */
bms_battery_t bms_battery = {0};


/* Constants ---------------------------------------------------------------------------------------------------------*/

/**
 * @brief 电池默认配置参数
 * @note  定义电池设计容量、充放电电压阈值、
 *        静置判断条件及库仑积分修正系数。
 */
const battery_config_t battery_config =
{
    .design_capacity_mah  = 5000.0f,  /**< 电池设计容量，单位 mAh */
    .full_voltage_v       = 4.15f,    /**< 电池满充电压，单位 V */
    .cutoff_voltage_v     = 3.00f,    /**< 电池放电截止电压，单位 V */
    .rest_current_ma      = 80.0f,    /**< 静置电流判断阈值，单位 mA */
    .rest_dvdt_v_per_s    = 0.02f,    /**< 静置电压变化率阈值，单位 V/s */
    .rest_time_ms         = 30000U,   /**< OCV 修正要求的连续静置时间，单位 ms */
    .charge_efficiency    = 1.300f,   /**< 充电库仑积分修正系数 */
    .discharge_efficiency = 1.500f    /**< 放电库仑积分修正系数 */
};


/* Exported functions ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : app_bms_Restore
//  Description: 从 Flash 恢复电池 SOC/SOH 及累计电量数据
//  Param      : None
//  Return     : None
//  Others     : 从 SOC 参数分区读取 battery_soc_t 历史数据，
//               并恢复至 bms_battery.soc_info；
//               参数有效性由 Flash 参数管理模块处理
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
void app_bms_Restore(void)
{
    /* 从 SOC 参数分区恢复电池历史信息。 */
    param_soc_read((uint8_t *)&bms_battery.soc_info, sizeof(battery_soc_t));
}


/*******************************************************************************
//  Function   : app_bms_Save
//  Description: 将当前电池 SOC/SOH 及累计电量数据保存至 Flash
//  Param      : None
//  Return     : None
//  Others     : 将 bms_battery.soc_info 写入 SOC 参数分区；
//               Flash 擦除及编程操作由参数管理模块完成
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
void app_bms_Save(void)
{
    /* 保存电池 SOC/SOH 及累计充放电统计信息。 */
    param_soc_save((uint8_t *)&bms_battery.soc_info, sizeof(battery_soc_t));
}


/*******************************************************************************
//  Function   : app_bms_Init
//  Description: 初始化 BMS 应用层功能模块
//  Param      : None
//  Return     : None
//  Others     : 绑定默认电池配置并清除 SOC 初始化标志；
//               从 Flash 恢复电池历史数据；
//               初始化电池 ADC 数据换算模块；
//               初始化 IP5326 KEY 控制状态机并请求唤醒
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
void app_bms_Init(void)
{
    /* 绑定电池配置参数并清除 SOC 初始化标志。 */
    bms_battery.configInfo = &battery_config;
    bms_battery.soc_Init   = false;

    /* 恢复 Flash 保存的电池历史数据。 */
    app_bms_Restore();

    /* 初始化电池 ADC 数据换算模块。 */
    bms_convert_Init();

    /* 初始化 IP5326 KEY 控制状态机。 */
    bms_key_Init();

    /* 请求唤醒 IP5326。 */
    bms_key_Request(BMS_KEY_WAKEUP);
}


/*******************************************************************************
//  Function   : app_bms_key_ctrl
//  Description: 根据系统电源状态管理 IP5326 KEY 控制请求
//  Param      : None
//  Return     : None
//  Others     : 系统关机时直接退出，待机请求暂时禁用；
//               系统开机时根据上一次电源状态请求唤醒；
//               正常运行期间每隔约 3000ms 请求一次唤醒；
//               当前电流方向判断已禁用
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
void app_bms_key_ctrl(void)
{
    static timer_base_t _time = {0};
    static uint8_t lastpower = 0;

    /* 系统关机时不执行后续 KEY 唤醒处理。 */
    if (System.logic.power == 0)
    {
        /* 当前暂不通过 KEY 请求 IP5326 待机。 */
        //bms_key_Request(BMS_KEY_STANDBY);
        return;
    }
    else
    {
        /*
         * 当前电源状态与上次记录状态相同时，
         * 请求唤醒 IP5326 并复位周期计时器。
         */
        if (lastpower == System.logic.power)
        {
            bms_key_Request(BMS_KEY_WAKEUP);
            timer_base_Rst(&_time);
        }
    }

    /* 更新上一次设备电源状态。 */
    lastpower = System.logic.power;

    /*
     * 周期性执行 IP5326 唤醒请求。
     * 当前电池电流方向判断已注释，不限制充放电状态。
     */
    // if (bms_battery.current_ma < 0)
    {
        if (timer_base_Count(&_time) > 3000U)
        {
            bms_key_Request(BMS_KEY_WAKEUP);
            timer_base_Rst(&_time);
        }
    }
}


/*******************************************************************************
//  Function   : app_bms_state_update
//  Description: 根据电池电流及 IP5326 反馈更新电池运行状态
//  Param      : None
//  Return     : None
//  Others     : 根据当前电池电流判断充电、放电及其他状态；
//               当 IP5326 反馈充电完成时，将状态覆盖为 BAT_STATE_FULL
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
void app_bms_state_update(void)
{
    /* 根据电池电流判断当前充放电状态。 */
    bms_battery.state = bms_battery_state(bms_battery.current_ma);

    /* IP5326 反馈充满时，优先使用充满状态。 */
    if (bms_status_GetStatus()->state == IP5326_STATUS_FULL)
    {
        bms_battery.state = BAT_STATE_FULL;
    }
}


/*******************************************************************************
//  Function   : app_bms_soc_update
//  Description: 执行电池 SOC 初始化、库仑积分及 SOH 更新
//  Param      : curr_adc - 当前电池电流 ADC 采样值
//  Return     : None
//  Others     : SOC 未初始化时，检查相邻电压和电流采样变化；
//               满足稳定次数要求后根据 OCV 估算初始 SOC；
//               正常启动时初始化 SOC/SOH 并校准电流采样；
//               睡眠恢复时仅允许 OCV 估算值向下修正 SOC；
//               初始化完成后根据 ADC 累计采样间隔更新 SOC/SOH
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
void app_bms_soc_update(uint16_t curr_adc)
{
    static int Cnt = 0;
    static double lastVol  = 0.0;
    static double lastCurr = 0.0;

    /* SOC 尚未初始化时，检查相邻电压及电流采样变化。 */
    if (bms_battery.soc_Init == false)
    {
        /*
         * 电压变化小于 20mV、电流变化小于 30mA 时，
         * 认为本次采样满足连续稳定条件。
         */
        if ((bms_soc_abs(lastVol  - bms_battery.voltage_v)  < 0.02)
        &&  (bms_soc_abs(lastCurr - bms_battery.current_ma) < 50.0))
        {
            Cnt++;

            /*
             * 正常启动要求稳定计数超过 20 次；
             * 睡眠恢复要求稳定计数超过 3 次。
             */
            if ((Cnt > 20 && System.soc_sleep == false)
            ||  (Cnt > 1  && System.soc_sleep == true))
            {
                /* 根据当前电池电压查询 OCV-SOC 映射表。 */
                float real_soc = bms_soc_from_ocv(bms_battery.voltage_v);

                if (System.soc_sleep == false)
                {
                    /* 正常启动时使用 OCV 估算值作为初始 SOC。 */
                    bms_battery.soc_info.soc = real_soc;

                    /* 初始化 SOC 库仑积分及 SOH 统计模块。 */
                    bms_soc_init(&bms_battery, bms_battery.soc_info.soc);
                    bms_soh_init(&bms_battery);

                    /* 根据当前 ADC、电池电压及补偿参数校准电流采样。 */
                    bms_battery_current_calibrate(curr_adc,bms_battery.voltage_v,-18);
                }
                else
                {
                    /*
                     * 睡眠恢复时，只有 OCV 估算 SOC 更低，
                     * 才向下修正当前保存的 SOC。
                     */
                    if (real_soc < bms_battery.soc_info.soc)
                    {
                        bms_battery.soc_info.soc = real_soc;
                    }
                    System.logic.fan_mode  = sleep_ctrl.rouse.bit.fan_btn  ? FAN_MODE_1         : FAN_MODE_0;
                    System.logic.mist_mode = sleep_ctrl.rouse.bit.mist_btn ? MIST_MODE_CONTINUE : MIST_MODE_CLOSE;
                    
                }

                /* 标记 SOC 初始化完成并清除睡眠恢复状态。 */
                bms_battery.soc_Init = true;
                System.soc_sleep     = false;
                Cnt = 0;
            }
        }

        /* 保存本次采样值，供下一次稳定性判断使用。 */
        lastVol  = bms_battery.voltage_v;
        lastCurr = bms_battery.current_ma;
    }
    else
    {
        /*
         * 使用 ADC 累计采样间隔更新 SOC。
         * SOC 更新成功后继续执行 SOH 更新。
         */
        if (bms_soc_update(&bms_battery, SAMPLE_ACCUM_COUNT))
        {
            (void)bms_soh_update(&bms_battery);
        }
    }
}


/*******************************************************************************
//  Function   : battery_current
//  Description: 根据 ADC 采样及充电状态估算电池充放电电流
//  Param      : adcValue - 各 ADC 通道累计采样后的数据数组
//  Return     : 估算电池电流，单位 mA；正值表示充电，负值表示放电
//  Others     : 当前使用分项负载电流及 SOC 充电电流模型；
//               分别计算风机、雾化及系统基础负载；
//               根据 SOC 查询参考充电电流；
//               USB 充电允许时，按 2400mA 总电流预算限制充电电流；
//               USB 充电不允许时，返回负载电流的负值；
//               原电池电流 ADC 直接换算接口暂时禁用
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
double battery_current(const double adcValue[BMS_ADC_NUM])
{
#if 1
	double current = bms_battery_current(adcValue[BMS_ADC_CURRENT], bms_battery.voltage_v);
    /* 使用电池电流 ADC 采样值直接换算充放电电流。 */
	if (System.logic.usb_present
    &&  protocol_data.ctrl.prohibit_charging == 0
    &&  System.io_real.bit.vin_ctrl == false)
	{
		current = current <= 0 ? 1 : current;
	}
	
    return current;
#else
    /* 估算风机及雾化功能对应的电池侧负载电流。 */
    bms_battery.fan_current_ma  = bms_fan_battery_current(adcValue[BMS_ADC_FAN],   bms_battery.voltage_v);
    bms_battery.mist_current_ma = bms_mist_battery_current(adcValue[BMS_ADC_MIST], bms_battery.voltage_v);

    /* 根据设备电源及显示状态估算系统基础负载电流。 */
    if (System.logic.power)
    {
        bms_battery.system_current_ma = System.logic.display_flg ? 48 : 24;
    }
    else
    {
        bms_battery.system_current_ma = System.logic.usb_present ? 24 : 17;
    }

    /* 累加风机、雾化及系统基础负载电流。 */
    bms_battery.load_current_ma = (bms_battery.fan_current_ma + bms_battery.mist_current_ma + bms_battery.system_current_ma);

    /* 根据当前 SOC 查表获取参考充电电流。 */
    bms_battery.charge_current_ma = bms_soc_get_charge_current(bms_battery.soc_info.soc * 10);

    /*
     * 判断 USB 已插入、协议未禁止充电，
     * 且 VIN 控制状态满足充电条件。
     */
    if (System.logic.usb_present
    &&  protocol_data.ctrl.prohibit_charging == 0
    &&  System.io_real.bit.vin_ctrl == false)
    {
        /*
         * 总负载电流超过 2400mA 时，
         * 当前模型固定返回 1mA。
         */
        if (bms_battery.load_current_ma > 2400)
        {
            return 1;
        }
        else
        {
            /*
             * 可用于充电的电流预算：
             * 2400mA 减去当前总负载电流。
             *
             * 充电电流取 SOC 参考值与剩余预算中的较小值。
             */
            if (bms_battery.charge_current_ma > (2400 - bms_battery.load_current_ma))
            {
                return (2400 - bms_battery.load_current_ma);
            }
            else
            {
                return bms_battery.charge_current_ma;
            }
        }
    }
    else
    {
        /* USB 不满足充电条件时，按总负载电流估算放电电流。 */
        return -bms_battery.load_current_ma;
    }
#endif
}


/*******************************************************************************
//  Function   : app_bms_1ms_task
//  Description: 执行 BMS 应用层 1ms 周期任务
//  Param      : None
//  Return     : None
//  Others     : 更新 IP5326 KEY 状态机及 LED 反馈；
//               ADC 累计采样完成后换算电池电压、估算电流及 USB 电压；
//               更新充放电状态，并执行 SOC 初始化或库仑积分；
//               最后处理 IP5326 KEY 周期控制
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
void app_bms_1ms_task(void)
{
    /* 推进 IP5326 KEY 非阻塞控制状态机。 */
    bms_key_1ms_task();

    /* 更新 IP5326 LED 反馈状态。 */
    bms_status_check(bms_battery.state);

    /* ADC 累计采样完成后执行 BMS 数据处理。 */
    if (sample_accum_get(bms_battery.adcValue))
    {
        /* 根据 ADC 数据换算电池电压。 */
        bms_battery.voltage_v  = bms_battery_voltage(bms_battery.adcValue[BMS_ADC_VOLTAGE]);

        /* 根据 ADC 及当前负载模型估算电池充放电电流。 */
        bms_battery.current_ma = battery_current(bms_battery.adcValue);

        /* 根据 ADC 数据换算 USB 输入电压。 */
        bms_battery.usb_in_v   = bms_usb_in_voltage(bms_battery.adcValue[BMS_ADC_USB_VOLTAGE],bms_battery.voltage_v);

        /* 更新电池充放电运行状态。 */
        app_bms_state_update();

        /* 执行 SOC 初始化、库仑积分及 SOH 更新。 */
        app_bms_soc_update(bms_battery.adcValue[BMS_ADC_CURRENT]);
		
    }

    /* 根据设备电源状态管理 IP5326 KEY 请求。 */
    app_bms_key_ctrl();
}
