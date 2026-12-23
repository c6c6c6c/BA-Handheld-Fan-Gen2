
/**
 ***********************************************************************************************************************
 * @file    app_logic.c
 * @brief   应用层设备控制，实现按键处理、电源管理、电流校准、故障联锁及风机异常检测
 * @author  Su Jiawei
 * @version 1.0.0
 * @date    2025-09-03
 ***********************************************************************************************************************
 * @copyright Copyright (c) 1999-2025 ShenZhen H&T Control Technology Co., Ltd. All rights reserved.
 ***********************************************************************************************************************
 */

/* Includes ----------------------------------------------------------------------------------------------------------*/

#include "bsp_tim16.h"

#include "app_sampling.h"
#include "app_protect.h"
#include "app_display.h"
#include "app_system.h"
#include "app_logic.h"
#include "app_bms.h"

#include "bms_config.h"
#include "timer_base.h"
#include "button.h"
#include "fan.h"
#include "param.h"

#include "bms_convert.h"
#include "bms_soc.h"

/* Macro -------------------------------------------------------------------------------------------------------------*/


/* Variables ---------------------------------------------------------------------------------------------------------*/

/**
 * @brief 设备运行状态持久化缓存
 * @note  保存风机档位、雾化模式及设备电源状态。
 *
 *        通过比较当前运行状态与缓存内容，
 *        判断是否需要更新 Flash 中的系统参数。
 */
logic_save_t logic_save = {FAN_MODE_0, MIST_MODE_CLOSE, false};

/**
 * @brief 风机 ADC 差分滑动窗口运行状态
 * @note  保存电机采样序号、最近采样值、差分窗口、
 *        有效样本数量、窗口累计差分及循环写入索引。
 */
motor_diff_t fan_curr_diff;

/* Exported functions ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : app_logic_Restore
//  Description: 从 Flash 恢复设备运行状态
//  Param      : None
//  Return     : None
//  Others     : 从 SYSTEM 参数分区读取设备运行状态；
//               恢复风机档位、雾化模式及系统电源状态；
//               同步 lastpower，避免恢复时误判电源状态切换；
//               参数有效性由底层参数管理模块负责
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
void app_logic_Restore(void)
{
    /* 从 Flash 读取已保存的设备运行参数。 */
    param_system_read((uint8_t *)&logic_save, sizeof(logic_save_t));

    /* 恢复风机档位及雾化工作模式。 */
    System.logic.fan_mode  = logic_save.fan_mode;
    System.logic.mist_mode = logic_save.mist_mode;

    /* 恢复系统电源状态并同步上一次电源状态。 */
    System.logic.lastpower = logic_save.power;
    System.logic.power     = logic_save.power;
}


/*******************************************************************************
//  Function   : app_logic_Save
//  Description: 检测设备运行状态变化并保存至 Flash
//  Param      : None
//  Return     : None
//  Others     : 比较当前运行状态与历史保存缓存；
//               风机档位、雾化模式或电源状态变化时更新缓存；
//               调用 param_system_save() 保存至 SYSTEM 参数分区；
//               不保存实时采样、故障状态及运行计时
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
void app_logic_Save(void)
{
    /* 检测需要持久化的运行参数是否发生变化。 */
    if (logic_save.fan_mode  != System.logic.fan_mode
    ||  logic_save.mist_mode != System.logic.mist_mode
    ||  logic_save.power     != System.logic.power)
    {
        /* 同步最新运行状态至保存缓存。 */
        logic_save.fan_mode  = System.logic.fan_mode;
        logic_save.mist_mode = System.logic.mist_mode;
        logic_save.power     = System.logic.power;

        /* 将运行状态保存至 Flash。 */
        param_system_save((uint8_t *)&logic_save, sizeof(logic_save_t));
    }
}


/*******************************************************************************
//  Function   : btn_fan_event
//  Description: 处理风机按键事件及运行档位切换
//  Param      : event           - 当前风机按键事件
//               triggerInterval - 长按保持事件计数阈值
//  Return     : None
//  Others     : 长按保持期间请求刷新显示并累计事件计数；
//               短按释放时切换风机档位；
//               风机关闭时切换至 FAN_MODE_1；
//               其他档位通过递减方式切换；
//               档位变化后设置显示刷新标志
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void btn_fan_event(button_event_t event, uint16_t triggerInterval)
{
    static uint16_t Cnt = 0U;

    switch (event)
    {
        case BUTTON_EVENT_LONG_PRESS_HOLD:
        {
            /* 长按期间请求刷新显示状态。 */
            System.logic.highlight_flg = true;

            /* 累计长按保持事件次数，到达阈值后清零。 */
            if (++Cnt >= triggerInterval)
            {
                Cnt = 0U;
            }

            break;
        }

        case BUTTON_EVENT_SHORT_PRESS_RELEASE:
        {
            /* 更新内部事件计数。 */
            Cnt = triggerInterval;

            /* 风机关闭时切换至第一档。 */
            if (System.logic.fan_mode == FAN_MODE_0)
            {
                System.logic.fan_mode = FAN_MODE_1;
            }
            else
            {
                /* 当前档位递减。 */
                System.logic.fan_mode--;
            }

            /* 原档位循环处理方式，当前未启用。 */
            //System.logic.fan_mode %= FAN_MODE_TYPE_NUM;

            /* 通知显示模块刷新风机档位。 */
            System.logic.highlight_flg = true;
            System.logic.display_usb_pass_state = 1;

            break;
        }

        default:
        {
            /* 其他按键事件不修改风机档位。 */
            Cnt = triggerInterval;
            break;
        }
    }
}


/*******************************************************************************
//  Function   : btn_mist_event
//  Description: 处理雾化按键事件及工作模式切换
//  Param      : event           - 当前雾化按键事件
//               triggerInterval - 长按保持事件计数阈值
//  Return     : None
//  Others     : 长按保持期间更新事件计数及显示状态；
//               短按释放时切换至下一雾化模式；
//               雾化模式按照 MIST_MODE_NUM 循环；
//               从关闭状态切换时清除雾化累计工作时间；
//               模式变化后请求刷新显示
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void btn_mist_event(button_event_t event, uint16_t triggerInterval)
{
    static uint16_t Cnt = 0U;

    switch (event)
    {
        case BUTTON_EVENT_LONG_PRESS_HOLD:
        {
            /* 长按期间请求刷新显示状态。 */
            System.logic.highlight_flg = true;

            /* 累计长按保持事件次数。 */
            if (++Cnt >= triggerInterval)
            {
                Cnt = 0U;
            }

            break;
        }

        case BUTTON_EVENT_SHORT_PRESS_RELEASE:
        {
            /* 更新内部事件计数。 */
            Cnt = triggerInterval;

            /* 从关闭状态启动雾化时清除本次累计工作时间。 */
            if (System.logic.mist_mode == MIST_MODE_CLOSE)
            {
                System.logic.mistTimes = 0;
            }

            /* 雾化模式递增并按照模式总数循环。 */
            System.logic.mist_mode++;
            System.logic.mist_mode %= MIST_MODE_NUM;

            /* 通知显示模块刷新雾化状态。 */
            System.logic.highlight_flg = true;
            System.logic.display_usb_pass_state = 1;

            break;
        }

        default:
        {
            /* 其他按键事件不修改雾化工作模式。 */
            Cnt = triggerInterval;
            break;
        }
    }
}


/*******************************************************************************
//  Function   : btn_power_event
//  Description: 根据启动等待、SOC 初始化及电源按键状态管理系统电源
//  Param      : None
//  Return     : None
//  Others     : 系统启动初期等待至少 2000 次任务调用；
//               SOC 未初始化完成时强制保持关机状态；
//               根据启动阶段电源按键状态决定是否恢复历史参数；
//               首次满足启动条件后设置 save_flg；
//               正常运行期间根据电源按键实时状态更新电源标志
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void btn_power_event(void)
{
    static uint16_t first = 0;
    static bool IsAllowRead = true;

    /*
     * 启动等待尚未完成或 SOC 尚未初始化时，
     * 强制保持设备关机并禁止进入正常运行阶段。
     */
    if (first < 2000)
    {
        System.logic.power    = 0;
        System.logic.save_flg = false;

        first++;

		/*
		 * 启动超过 50 次任务调用后，
		 * 若电源按键未按下，则不允许恢复历史运行状态。
		 */
		if (botton_getCurrState(BUTTON_ITEM_POWER) != BUTTON_PRESS && first > 50)
		{
			IsAllowRead = false;
		}
        return;
    }
    else
    {
        /*
         * 首次满足正常运行条件时，
         * 根据启动阶段记录的标志决定是否恢复 Flash 参数。
         */
        if (System.logic.save_flg == false)
        {
            if (IsAllowRead)
            {
                app_logic_Restore();
            }

            /* 标记启动阶段完成。 */
            System.logic.save_flg = true;
        }
    }

    /* 根据电源按键当前状态更新设备开关机标志。 */
    if (botton_getCurrState(BUTTON_ITEM_POWER) == BUTTON_PRESS && bms_battery.soc_Init)
    {
        System.logic.power = 1;
    }
    else
    {
        System.logic.power = 0;
    }
}


/*******************************************************************************
//  Function   : usb_in_event
//  Description: 更新 USB 输入状态并触发显示刷新
//  Param      : None
//  Return     : None
//  Others     : 通过 BMS_IO_USB_IS_PRESENT() 读取 USB 输入状态；
//               将检测结果同步至系统逻辑状态；
//               检测 USB 插入或拔出状态变化；
//               状态变化超过 20ms 后请求显示刷新；
//               该函数未对 USB 状态本身执行稳定去抖
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void usb_in_event(void)
{
    static bool last_usb       = false;
    static bool highlight_flg  = false;
    static timer_base_t _timer = {0};

    /* 读取当前 USB 输入检测状态。 */
    System.logic.usb_present = BMS_IO_USB_IS_PRESENT();

    /* 检测 USB 输入状态是否发生变化。 */
    if (last_usb != System.logic.usb_present)
    {
        highlight_flg = true;
        last_usb      = System.logic.usb_present;
    }

    /* USB 状态发生变化后等待显示刷新延时。 */
    if (highlight_flg)
    {
        if (timer_base_Count(&_timer) > 20)
        {
            System.logic.highlight_flg = true;
            highlight_flg              = false;
        }
        System.logic.display_usb_pass_state = 1;
    }
    else
    {
        /* 无待处理显示事件时复位计时器。 */
        timer_base_Rst(&_timer);
    }
}


/*******************************************************************************
//  Function   : app_dev_static_curr_adjust
//  Description: 根据设备静态负载及电流稳定性执行电池电流校准
//  Param      : None
//  Return     : None
//  Others     : 按 SAMPLE_ACCUM_COUNT 对应周期执行；
//               比较本次与上次电池电流的绝对变化量；
//               要求风机和雾化均关闭；
//               根据 USB 输入及 VIN 控制状态判断校准条件；
//               电池电流低于 -100mA 且变化量小于 50mA 时累计；
//               连续满足条件达到 10 次后调用电流校准接口；
//               根据显示亮度选择不同的电流补偿参数
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void app_dev_static_curr_adjust(void)
{
    static timer_base_t _timer = {0};
    static uint32_t Cnt = 0;
    static double last_current_ma;

    double diff_current_ma;
	
	if(bms_battery.soc_Init == false){return;}

    /* 仅在指定采样周期到达后更新。 */
    if (!timer_base_Timing(&_timer, SAMPLE_ACCUM_COUNT))
    {
        return;
    }

    /* 计算相邻两次电池电流的变化量。 */
    diff_current_ma = last_current_ma - bms_battery.current_ma;
    last_current_ma = bms_battery.current_ma;

    /* 将电流差值转换为绝对值。 */
    diff_current_ma = diff_current_ma < 0.0 ? -diff_current_ma : diff_current_ma;

    /*
     * 静态电流校准条件：
     * 1. 雾化处于关闭模式；
     * 2. 风机处于关闭档位；
     * 3. USB 未插入，或 USB 已插入且 VIN 控制有效；
     * 4. 电池电流低于 -100mA；
     * 5. 相邻两次电流变化小于 50mA。
     */
    if ((System.logic.mist_mode == MIST_MODE_CLOSE)
    &&  (System.logic.fan_mode == FAN_MODE_0)
    &&  (System.logic.usb_present == false || (System.logic.usb_present && System.io_real.bit.vin_ctrl))
    &&  !(bms_battery.current_ma < 0 && bms_battery.current_ma > -100)
    &&  (diff_current_ma < 50))
    {
        /* 累计连续满足静态电流校准条件的次数。 */
        Cnt++;

        /* 达到 10 次稳定采样后执行电流校准。 */
        if (Cnt >= 10)
        {
            /*
             * 根据 AiP650E 当前亮度选择补偿参数，
             * 以区分不同显示负载对应的静态电流。
             */
            if (aip650e.ctrl.bit.brightness == BRIGHTNESS_7_LEVEL)
            {
                bms_battery_current_calibrate(bms_battery.adcValue[BMS_ADC_CURRENT],bms_battery.voltage_v,-63);
            }
            else
            {
                bms_battery_current_calibrate(bms_battery.adcValue[BMS_ADC_CURRENT],bms_battery.voltage_v,-14);
            }
        }
    }
    else
    {
        /* 校准条件失效时重新累计稳定采样次数。 */
        Cnt = 0;
    }
}


/*******************************************************************************
//  Function   : app_dev_limit
//  Description: 根据电池 SOC、电压及限制标志管理负载限制
//  Param      : None
//  Return     : None
//  Others     : SOC 低于 0.5% 或限制标志有效时关闭风机和雾化；
//               按指定采样周期检测限制标志恢复条件；
//               系统关机或电池充电电流超过 50mA，且 SOC 已初始化时
//               清除限制标志；
//               电池端电压低于 3.05V 时重新设置限制标志；
//               电压限制条件在当前调用中晚于负载关闭判断执行
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void app_dev_limit(void)
{
    static timer_base_t _timer = {0};
	static uint16_t     smallCurrCnt = 0;
	
	if(bms_battery.soc_Init == false){return;}

    /* 电池 SOC 过低或限制标志有效时关闭负载。 */
    if (bms_battery.soc_info.soc < APP_LOGIC_CLOSE_LOADER_SOC || System.logic.limit_update)
    {
        System.logic.mist_mode = MIST_MODE_CLOSE;
        System.logic.fan_mode  = FAN_MODE_0;
    }

    /* 仅在指定采样周期执行电压及限制状态更新。 */
    if (!timer_base_Timing(&_timer, SAMPLE_ACCUM_COUNT))
    {
        return;
    }

    /*
     * 系统关机或电池电流大于 50mA，
     * 且 SOC 已经初始化时清除限制标志。
     */
    if (System.logic.power == false || bms_battery.current_ma > 50)
    {
        //System.logic.limit_update = false;
    }

    if(fan.ramp.realPwm == fan.ramp.tagrtPwm
    && System.logic.fan_mode    > FAN_MODE_0 
    && System.logic.fan_mode    < FAN_MODE_TYPE_NUM
    && bms_battery.current_ma   < 0
    && bms_battery.current_ma   > -700
    && bms_battery.soc_info.soc < 10)
    {
        smallCurrCnt++;
    }
    else
    {
        smallCurrCnt = 0;
    }

    /* 电池电压低于 3.05V 时设置负载限制标志。 */
    if (bms_battery.voltage_v < 3.05 || smallCurrCnt > 2)
    {
        //System.logic.limit_update = true;
        if(bms_battery.soc_info.soc >= APP_LOGIC_CLOSE_LOADER_SOC)
        {
            bms_soc_force_set(&bms_battery, 0.49f);
        }
    }
}


/*******************************************************************************
//  Function   : app_logic_fault
//  Description: 执行系统保护联锁及欠压 SOC 强制修正
//  Param      : None
//  Return     : None
//  Others     : 当电池欠压、过流或高温保护锁存时关闭风机和雾化；
//               记录电池欠压实时故障持续时间；
//               满足条件时将 SOC 强制修正至 0.49%；
//               通过 soc_forced 避免重复强制修正；
//               欠压锁存解除且满足恢复条件时触发 SOC 重新初始化；
//               同步记录前一次欠压实时及锁存状态
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void app_logic_fault(void)
{
    static bool soc_forced = false;

    static bool last_hold_batteryLow;
    static bool last_real_batteryLow;

    static uint32_t batteryLow_Cnt;

    /*
     * 电池欠压、过流或高温保护锁存时，
     * 强制关闭风机及雾化目标工作模式。
     */
    if (System.fault_hold.bit.batteryLow
    ||  System.fault_hold.bit.currentHigh
    ||  System.fault_hold.bit.tempHigh)
    {
        System.logic.fan_mode  = FAN_MODE_0;
        System.logic.mist_mode = MIST_MODE_CLOSE;
    }

    /*
     * 电池欠压锁存解除后，
     * 若此前存在欠压锁存且计数超过 2000，
     * 同时参考 SOC 大于 10%，则请求重新初始化 SOC。
     */
    if (!System.fault_hold.bit.batteryLow)
    {
        if (last_hold_batteryLow
        &&  batteryLow_Cnt > 2000
        &&  bms_battery.soc_info.static_soc > 10.0)
        {
            bms_battery.soc_Init      = false;
            System.logic.limit_update = false;
        }
    }

    /* 电池实时欠压故障刚出现时清除持续计数。 */
    if (System.fault_real.bit.batteryLow && !last_real_batteryLow)
    {
        batteryLow_Cnt = 0;
    }
    /* 电池实时欠压故障持续存在时累计计数。 */
    else if (System.fault_real.bit.batteryLow)
    {
        batteryLow_Cnt++;
    }

    /*
     * 欠压锁存有效、SOC 高于 0.49%，
     * 且实时欠压计数小于 2000 时尝试强制修正 SOC。
     *
     * 首次修正成功后通过 soc_forced 阻止重复执行。
     * 修正失败时下一次调用仍会继续尝试。
     */
    if (System.fault_hold.bit.batteryLow
    &&  bms_battery.soc_info.soc >= APP_LOGIC_CLOSE_LOADER_SOC
    &&  batteryLow_Cnt < 2000)
    {
        if (!soc_forced)
        {
            soc_forced = bms_soc_force_set(&bms_battery, 0.49f);
        }
    }
    else
    {
        /* 当前强制修正条件失效时允许后续再次修正。 */
        soc_forced = false;
    }

    /* 保存欠压故障历史状态，用于下一次变化检测。 */
    last_hold_batteryLow = System.fault_hold.bit.batteryLow;
    last_real_batteryLow = System.fault_real.bit.batteryLow;
}


/*******************************************************************************
//  Function   : app_dev_logic
//  Description: 管理设备电源、运行计时及实际负载输出
//  Param      : None
//  Return     : None
//  Others     : 关机时关闭目标负载并累计连续关机时间；
//               开机时累计连续运行及风机、雾化工作时间；
//               检测电源状态切换并初始化相关计时；
//               雾化累计运行达到 40 分钟时关闭雾化；
//               临时负载关闭标志有效时优先关闭实际输出；
//               最后同步上一周期的设备电源状态
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void app_dev_logic(void)
{
    if (System.logic.power == 0)
    {
        /* 系统关机时关闭风机及雾化目标工作模式。 */
        System.logic.fan_mode  = FAN_MODE_0;
        System.logic.mist_mode = MIST_MODE_CLOSE;
		
		
        /* 累计连续关机时间。 */
        System.logic.offTimes++;

        /* 设备由开机切换至关机时重置相关计数。 */
        if (System.logic.lastpower != System.logic.power)
        {
            System.logic.offTimes = 0U;
            System.logic.onTimes  = 0U;
        }
    }
    else
    {
        /* 累计连续开机时间。 */
        System.logic.onTimes++;

        /* 设备由关机切换至开机时执行运行状态初始化。 */
        if (System.logic.lastpower != System.logic.power)
        {
            /* 初始化本次开机的风机及雾化目标模式。 */
            System.logic.fan_mode  = FAN_MODE_0;
            System.logic.mist_mode = MIST_MODE_CLOSE;

            /* 清除连续运行及功能累计时间。 */
            System.logic.offTimes  = 0U;
            System.logic.onTimes   = 0U;
            System.logic.fanTimes  = 0U;
            System.logic.mistTimes = 0U;

            /* 请求刷新显示内容。 */
            System.logic.highlight_flg = true;
        }

        /* 风机目标档位不为关闭时累计风机运行时间。 */
        if (System.logic.fan_mode != FAN_MODE_0)
        {
            System.logic.fanTimes++;
        }

        /* 雾化 PWM 占空比非零时累计雾化工作时间。 */
        if (System.logic.mist_duty != 0)
        {
            System.logic.mistTimes++;

            /* 雾化累计工作达到 40 分钟后关闭雾化目标模式。 */
            if (System.logic.mistTimes >= 60000 * 40)
            {
                System.logic.mist_mode = MIST_MODE_CLOSE;
            }
        }
    }

    /*
     * 同步实际负载输出。
     *
     * load_close_flg 有效时临时关闭风机和雾化，
     * 不修改应用层保存的目标模式。
     */
    if (System.logic.load_close_flg || System.logic.power == 0)
    {
        fan_set_speedmode(FAN_MODE_0);
        app_mist_setMode(MIST_MODE_CLOSE);
    }
    else
    {
        /* 按应用层目标模式更新风机及雾化实际输出。 */
        fan_set_speedmode(System.logic.fan_mode);
        app_mist_setMode(System.logic.mist_mode);
    }

    /* 保存当前电源状态，用于下一次状态切换检测。 */
    System.logic.lastpower = System.logic.power;
}


/*******************************************************************************
//  Function   : app_logic_1ms_task
//  Description: 执行应用层设备 1ms 周期控制任务
//  Param      : None
//  Return     : None
//  Others     : 更新风机及雾化按键事件；
//               启动完成后处理风机档位和雾化模式切换；
//               更新设备电源及 USB 输入状态；
//               执行低电量限制及保护故障联锁；
//               根据静态负载状态执行电流校准；
//               启动完成后更新实际负载及运行时间；
//               检测运行参数变化并保存至 Flash
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void app_logic_1ms_task(void)
{
    /* 更新风机及雾化按键状态与事件。 */
    button_event_Update(BUTTON_ITEM_FAN, 2000);
    button_event_Update(BUTTON_ITEM_MIST, 2000);

    /* 系统初始化完成后允许处理风机及雾化按键事件。 */
    if (System.logic.save_flg && bms_battery.soc_Init)
    {
        /* 处理风机按键事件。 */
        btn_fan_event(botton_getEvent(BUTTON_ITEM_FAN), 200);

        /* 处理雾化按键事件。 */
        btn_mist_event(botton_getEvent(BUTTON_ITEM_MIST), 200);
    }

    /* 根据电源键实时状态更新系统电源标志。 */
    btn_power_event();

    /* 更新 USB 输入状态。 */
    usb_in_event();

    /* 根据电池 SOC 和端电压执行负载限制。 */
    app_dev_limit();

    /* 根据保护状态执行负载联锁及欠压 SOC 修正。 */
    app_logic_fault();

    /* 根据设备静态电流条件执行采样校准。 */
    app_dev_static_curr_adjust();

    /*
     * 系统启动及状态恢复完成后，
     * 才执行实际负载控制和运行参数持久化。
     */
    if (System.logic.save_flg && bms_battery.soc_Init)
    {
        /* 更新实际负载输出及设备运行计时。 */
        app_dev_logic();

        /* 保存发生变化的设备运行参数。 */
        app_logic_Save();
    }
}


/* Private functions -------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : fan_usb_drop_check
//  Description: 检测 USB 输入电压突降并重置风机 PWM 渐变
//  Param      : None
//  Return     : None
//  Others     : 比较相邻两次读取的 USB 输入电压；
//               电压下降超过 2V 时标记突降事件；
//               未检测到突降时重置事件计时器；
//               风机运行档位不低于 3 档且系统开机时，
//               根据突降标志重新启动 PWM 渐变
//  Author     : Chen Liang 2026-10-30
*******************************************************************************/
static void fan_usb_drop_check(void)
{
    static double last_usb_v = 0.0;
    static bool boost_flg = false;
    static timer_base_t _timer_boost = {0};

    /* 检测 USB 电压是否较上一次采样下降超过 2V。 */
    boost_flg = (last_usb_v - bms_battery.usb_in_v) > 2.0;

    /* 保存当前 USB 输入电压。 */
    last_usb_v = bms_battery.usb_in_v;

    if (boost_flg == false)
    {
        /* 未检测到本次电压突降时复位事件计时。 */
        timer_base_Rst(&_timer_boost);
    }
    else
    {
        /* 突降事件计时超过 200ms 时清除当前标志。 */
        if (timer_base_Count(&_timer_boost) > 200U)
        {
            boost_flg = false;
        }
    }

    /*
     * 当前存在 USB 电压突降，
     * 且设备开机、风机档位不低于 3 档时，
     * 请求重新启动风机 PWM 渐变。
     */
    if (boost_flg && System.logic.power && (System.logic.fan_mode >= FAN_MODE_3))
    {
        fan_pwm_ramp_rst();
    }
}


/*******************************************************************************
//  Function   : motor_diff_rst
//  Description: 复位电机 ADC 差分滑动窗口
//  Param      : None
//  Return     : None
//  Others     : 清除窗口有效采样数量、累计差分及循环索引；
//               读取当前电机 ADC 采样序号及采样值作为初始基准；
//               不清除差分窗口数组；
//               后续新采样逐步重新填充滑动窗口
//  Author     : Chen Liang 2026-11-17
*******************************************************************************/
void motor_diff_rst()
{
    /* 复位滑动窗口运行状态。 */
    fan_curr_diff.count = 0;
    fan_curr_diff.sum   = 0;
    fan_curr_diff.index = 0;

    /* 保存当前采样序号及 ADC 值作为差分起点。 */
    fan_curr_diff.lastSeq = get_motor_seq();
    fan_curr_diff.lastVal = get_motor_val();
}


/*******************************************************************************
//  Function   : motor_diff_update
//  Description: 更新电机 ADC 差分滑动窗口
//  Param      : None
//  Return     : 当前窗口差分累计值，窗口未填满时返回 0
//  Others     : 仅在 ADC 采样序号发生变化时更新；
//               计算当前采样与上次采样之间的有符号差分；
//               窗口未满时直接累计差分值；
//               窗口已满时移除最旧差分并加入最新差分；
//               累计值为负表示窗口内采样值整体下降
//  Author     : Chen Liang 2026-11-17
*******************************************************************************/
int motor_diff_update()
{
    int diff;

    /* 仅处理 ADC 采样序号发生变化的新数据。 */
    if (fan_curr_diff.lastSeq != get_motor_seq())
    {
        uint16_t val = get_motor_val();

        /* 更新最近一次处理的 ADC 采样序号。 */
        fan_curr_diff.lastSeq = get_motor_seq();

        /* 计算本次采样与上一次采样的有符号差分。 */
        diff = val - fan_curr_diff.lastVal;

        if (fan_curr_diff.count < MOTOR_DIFF_WINDOW_MAX)
        {
            /* 窗口未填满时累计新差分并增加有效样本数。 */
            fan_curr_diff.count++;
            fan_curr_diff.sum += diff;
        }
        else
        {
            /* 窗口已满时移除最旧差分并加入新差分。 */
            fan_curr_diff.sum -= fan_curr_diff.window[fan_curr_diff.index];
            fan_curr_diff.sum += diff;
        }

        /* 将本次差分写入循环窗口。 */
        fan_curr_diff.window[fan_curr_diff.index] = diff;

        /* 更新循环写入索引。 */
        fan_curr_diff.index++;
        fan_curr_diff.index %= MOTOR_DIFF_WINDOW_MAX;

        /* 保存本次 ADC 采样值。 */
        fan_curr_diff.lastVal = val;
    }

    /* 窗口尚未填满时不返回有效差分结果。 */
    if (fan_curr_diff.count < MOTOR_DIFF_WINDOW_MAX)
    {
        return 0;
    }

    /* 返回当前窗口内的累计差分值。 */
    return fan_curr_diff.sum;
}


/*******************************************************************************
//  Function   : fan_step_fault_handle
//  Description: 根据电机 ADC 差分检测风机电流突降异常
//  Param      : None
//  Return     : None
//  Others     : 更新电机 ADC 差分窗口；
//               风机关闭时清除突降故障及相关计时；
//               PWM 渐变完成后执行电流突降检测；
//               根据雾化工作状态选择不同阈值；
//               检测到快速下降时置位故障并重置 PWM 渐变；
//               差分连续处于恢复区间超过 5s 后清除故障
//  Author     : Chen Liang 2026-11-17
*******************************************************************************/
static void fan_step_fault_handle()
{
    static timer_base_t _fault_timer    = {0};
    static timer_base_t _recovery_timer = {0};

    /* 更新电机 ADC 差分滑动窗口结果。 */
    System.fan_curr_diff = motor_diff_update();

    if (fan.mode == FAN_MODE_0)
    {
        /* 风机关闭时清除电流突降故障。 */
        System.err.bit.fan_step_err = 0;

        /* 复位故障及恢复计时器。 */
        timer_base_Rst(&_fault_timer);
        timer_base_Rst(&_recovery_timer);
    }
    else
    {
        /*
         * 仅在 PWM 实际值达到目标值后，
         * 执行电机采样差分异常检测。
         */
        if (fan.ramp.realPwm == fan.ramp.tagrtPwm)
        {
            bool recovery_flg = 0;
            bool fault_flg    = 0;

            /*
             * 根据雾化负载状态选择差分判断阈值。
             *
             * 雾化开启时采用较宽的恢复区间，
             * 降低雾化负载波动对检测结果的影响。
             */
            if (System.logic.mist_duty)
            {
                recovery_flg = System.fan_curr_diff < 18 && System.fan_curr_diff > -18;

                fault_flg = System.fan_curr_diff < -28;
            }
            else
            {
                recovery_flg = System.fan_curr_diff < 10 && System.fan_curr_diff > -10;

                fault_flg = System.fan_curr_diff < -20;
            }

            /*
             * 电机采样差分低于突降阈值时，
             * 认为存在快速下降异常。
             */
            if (fault_flg)
            {
                System.err.bit.fan_step_err = 1;

                /* 重新启动风机 PWM 渐变。 */
                //fan_pwm_ramp_rst();
            }

            /*
             * 差分保持在恢复区间时累计恢复时间，
             * 超过 5000ms 后清除突降故障。
             */
            if (recovery_flg)
            {
                if (timer_base_Count(&_recovery_timer) > 5000U)
                {
                    System.err.bit.fan_step_err = 0;
                }
            }
            else
            {
                /* 不满足恢复条件时重新累计恢复时间。 */
                timer_base_Rst(&_recovery_timer);
            }
        }
    }
}


/*******************************************************************************
//  Function   : fan_run_fault_check
//  Description: 检测风机运行采样异常及故障恢复
//  Param      : None
//  Return     : None
//  Others     : 风机关闭时清除运行故障并重置相关计时器；
//               风机运行时检查电机 ADC 采样值；
//               采样值低于 2 且持续超过 5s 时置位运行故障；
//               采样恢复至不低于 2 且持续超过 5s 后清除故障；
//               故障确认与恢复采用独立计时器
//  Author     : Chen Liang 2026-11-17
*******************************************************************************/
static void fan_run_fault_check()
{
    static timer_base_t _fault_timer    = {0};
    static timer_base_t _recovery_timer = {0};

    if (fan.mode == FAN_MODE_0)
    {
        /* 风机关闭时清除运行异常标志。 */
        System.err.bit.fan_err = 0;

        /* 复位故障及恢复计时器。 */
        timer_base_Rst(&_fault_timer);
        timer_base_Rst(&_recovery_timer);
    }
    else
    {
        /* 电机 ADC 采样值小于 2 时累计异常持续时间。 */
        if (get_motor_val() < 2)
        {
            if (timer_base_Count(&_fault_timer) > 5000U)
            {
                /* 异常持续超过 5s 后置位风机运行故障。 */
                System.err.bit.fan_err = 1;
            }

            /* 异常期间重新累计恢复时间。 */
            timer_base_Rst(&_recovery_timer);
        }
        else
        {
            /* ADC 采样恢复正常后累计恢复时间。 */
            if (timer_base_Count(&_recovery_timer) > 5000U)
            {
                /* 连续恢复超过 5s 后清除运行故障。 */
                System.err.bit.fan_err = 0;
            }

            /* 正常采样期间重新累计故障确认时间。 */
            timer_base_Rst(&_fault_timer);
        }
    }
}


/*******************************************************************************
//  Function   : charge_exti_load_handle
//  Description: 根据 USB 与 VIN 控制状态变化临时关闭负载
//  Param      : None
//  Return     : None
//  Others     : 根据 USB 输入与 VIN 控制状态生成组合标志；
//               组合条件由 true 变为 false 时触发负载临时关闭；
//               临时关闭时间超过 500ms 后自动恢复；
//               实际风机及雾化输出由 app_dev_logic() 控制；
//               不直接修改 VIN 控制引脚状态
//  Author     : Chen Liang 2026-10-30
*******************************************************************************/
void charge_exti_load_handle()
{
    /*
     * USB 已连接且 VIN 控制为 false 时，
     * 判定当前组合条件有效。
     */
    bool charge_flg =System.logic.usb_present && (System.io_real.bit.vin_ctrl == false);
    static bool last_flg       = false;
    static timer_base_t _timer = {0};

    /* 检测组合条件由 true 变为 false 的下降沿。 */
    if (!charge_flg && (last_flg != charge_flg))
    {
        /* 请求临时关闭风机及雾化输出。 */
        System.logic.load_close_flg = true;

        /* 重新开始累计负载关闭时间。 */
        timer_base_Rst(&_timer);
    }

    /* 临时关闭标志有效时检查持续时间。 */
    if (System.logic.load_close_flg)
    {
        if (timer_base_Count(&_timer) > 500U)
        {
            /* 超过 500ms 后撤销临时关闭请求。 */
            System.logic.load_close_flg = false;
        }
    }

    /* 保存当前组合状态用于下一次边沿检测。 */
    last_flg = charge_flg;
}


/*******************************************************************************
//  Function   : app_logic_load
//  Description: 执行风机运行异常及电源切换负载检测
//  Param      : None
//  Return     : None
//  Others     : 检测风机运行采样异常及故障恢复；
//               检测风机电流快速下降异常；
//               检测 USB 输入电压突降并重置 PWM 渐变；
//               检测 USB 与 VIN 状态变化并处理临时负载关闭；
//               由系统主循环调用，不受 1ms 周期任务限制
//  Author     : Chen Liang 2026-10-30
*******************************************************************************/
void app_logic_load(void)
{
    /* 检测风机运行故障及恢复条件。 */
    fan_run_fault_check();

    /* 检测电机 ADC 差分突降异常。 */
    fan_step_fault_handle();

    /* 检测 USB 电压突降并处理风机 PWM 渐变。 */
    fan_usb_drop_check();

    /* 检测 USB/VIN 状态变化及临时负载关闭。 */
    charge_exti_load_handle();
}
