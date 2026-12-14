
/**
 ***********************************************************************************************************************
 * @file    app_logic.c
 * @brief   应用层设备控制，实现按键处理、运行状态管理、故障联锁及风机异常检测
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
 * @note  保存风扇档位、雾化模式及电源状态。
 *        用于与当前运行状态比较，仅在参数变化时写入 Flash。
 */
logic_save_t logic_save = {FAN_MODE_0, MIST_MODE_CLOSE, false};


/* Exported functions ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : app_logic_Restore
//  Description: 从 Flash 恢复已保存的设备运行状态
//  Param      : None
//  Return     : None
//  Others     : 从 SYSTEM 参数分区读取 logic_save_t 数据；
//               将保存的风扇档位、雾化模式及电源状态恢复至 System.logic；
//               同步 lastpower，避免恢复时误判电源状态变化；
//               数据有效性及读取失败处理由参数管理模块负责
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
void app_logic_Restore(void)
{
    /* 从 Flash 恢复设备运行状态缓存。 */
    param_system_read((uint8_t *)&logic_save, sizeof(logic_save_t));

    /* 恢复风扇档位及雾化工作模式。 */
    System.logic.fan_mode  = logic_save.fan_mode;
    System.logic.mist_mode = logic_save.mist_mode;

    /* 同步当前及上一次电源状态。 */
    System.logic.lastpower = logic_save.power;
    System.logic.power     = logic_save.power;
}


/*******************************************************************************
//  Function   : app_logic_Save
//  Description: 检测设备运行状态变化并保存至 Flash
//  Param      : None
//  Return     : None
//  Others     : 比较当前运行状态与已保存的参数缓存；
//               仅当风扇档位、雾化模式或电源状态发生变化时更新缓存；
//               通过 param_system_save() 写入 SYSTEM 参数分区；
//               不保存运行计时、实时 PWM 参数及故障状态
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
void app_logic_Save(void)
{
    /* 检测需要持久化的设备运行参数是否发生变化。 */
    if (logic_save.fan_mode  != System.logic.fan_mode
    ||  logic_save.mist_mode != System.logic.mist_mode
    ||  logic_save.power     != System.logic.power)
    {
        /* 更新系统参数缓存。 */
        logic_save.fan_mode  = System.logic.fan_mode;
        logic_save.mist_mode = System.logic.mist_mode;
        logic_save.power     = System.logic.power;

        /* 将更新后的设备运行状态保存至 Flash。 */
        param_system_save((uint8_t *)&logic_save, sizeof(logic_save_t));
    }
}


/*******************************************************************************
//  Function   : btn_fan_event
//  Description: 处理风扇按键事件及运行档位切换
//  Param      : event           - 当前风扇按键事件
//               triggerInterval - 长按保持事件计数复位阈值
//  Return     : None
//  Others     : 短按释放时切换至下一风扇档位；
//               档位按照 FAN_MODE_TYPE_NUM 循环；
//               切换完成后置位显示标志；
//               长按保持事件仅更新内部计数，不改变风扇档位
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void btn_fan_event(button_event_t event, uint16_t triggerInterval)
{
    static uint16_t Cnt = 0U;

    switch (event)
    {
        case BUTTON_EVENT_LONG_PRESS_HOLD:
			System.logic.display_flg = true;
            /* 长按保持期间累计计数，达到阈值后清零。 */
            if (++Cnt >= triggerInterval)
            {
                Cnt = 0U;
            }
            break;

        case BUTTON_EVENT_SHORT_PRESS_RELEASE:

            /* 短按释放时更新内部计数。 */
            Cnt = triggerInterval;
			if(System.logic.fan_mode == FAN_MODE_0)
			{
				System.logic.fan_mode = FAN_MODE_1;
			}
			else
			{
				/* 风扇档位递增并循环切换。 */
				System.logic.fan_mode--;
			}

            //System.logic.fan_mode %= FAN_MODE_TYPE_NUM;

            /* 请求更新显示状态。 */
            System.logic.display_flg = true;
            break;

        default:

            /* 其他按键事件不改变风扇档位。 */
            Cnt = triggerInterval;
            break;
    }
}


/*******************************************************************************
//  Function   : btn_mist_event
//  Description: 处理雾化按键事件及工作模式切换
//  Param      : event           - 当前雾化按键事件
//               triggerInterval - 长按保持事件计数复位阈值
//  Return     : None
//  Others     : 短按释放时切换至下一雾化模式；
//               雾化模式按照 MIST_MODE_NUM 循环；
//               从关闭模式切换时清零雾化累计运行计时；
//               模式切换后置位显示标志；
//               长按保持事件仅更新内部计数
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void btn_mist_event(button_event_t event, uint16_t triggerInterval)
{
    static uint16_t Cnt = 0U;

    switch (event)
    {
        case BUTTON_EVENT_LONG_PRESS_HOLD:
			System.logic.display_flg = true;
            /* 长按保持期间累计计数，达到阈值后清零。 */
            if (++Cnt >= triggerInterval)
            {
                Cnt = 0U;
            }
            break;

        case BUTTON_EVENT_SHORT_PRESS_RELEASE:

            /* 短按释放时更新内部计数。 */
            Cnt = triggerInterval;

            /* 雾化从关闭状态切换时，清除累计运行计时。 */
            if (System.logic.mist_mode == MIST_MODE_CLOSE)
            {
                System.logic.mistTimes = 0;
            }

            /* 雾化模式递增并循环切换。 */
            System.logic.mist_mode++;
            System.logic.mist_mode %= MIST_MODE_NUM;

            /* 请求更新显示状态。 */
            System.logic.display_flg = true;
            break;

        default:

            /* 其他按键事件不改变雾化模式。 */
            Cnt = triggerInterval;
            break;
    }
}


/*******************************************************************************
//  Function   : btn_power_event
//  Description: 根据启动等待、SOC 初始化及电源键状态更新设备电源
//  Param      : None
//  Return     : None
//  Others     : 启动初期等待计数达到 2000，且要求 SOC 初始化完成；
//               等待期间强制关闭设备并禁止正常运行逻辑；
//               根据启动阶段电源键状态决定是否允许恢复历史参数；
//               满足启动条件后设置 save_flg；
//               根据电源键实时状态更新设备开关机标志
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void btn_power_event(void)
{
    static uint16_t first = 0;
    static bool IsAllowRead = true;

    /*
     * 启动等待计数未达到阈值，
     * 或电池 SOC 尚未完成初始化时，保持设备关机。
     */
    if (first < 2000 || bms_battery.soc_Init == false)
    {
        System.logic.power    = 0;
        System.logic.save_flg = false;

        /* 累计启动等待计数。 */

        if(first < 2000)
        {
            first++;

            /*
            * 启动超过 50 次调用后，
            * 如果电源键未保持按下，则禁止恢复历史运行状态。
            */
            if (botton_getCurrState(BUTTON_ITEM_POWER) != BUTTON_PRESS && first > 50)
            {
                IsAllowRead = false;
            }
        }
        else
        {
            IsAllowRead = false;
        }


        return;
    }
    else
    {
        /*
         * 首次满足启动条件时，
         * 根据启动阶段电源键状态决定是否恢复历史参数。
         */
        if (System.logic.save_flg == false)
        {
            if (IsAllowRead)
            {
                app_logic_Restore();
            }

            /* 标记启动初始化及运行状态恢复阶段完成。 */
            System.logic.save_flg = true;
        }
    }

    /* 根据电源键当前按下状态更新设备电源状态。 */
    if (botton_getCurrState(BUTTON_ITEM_POWER) == BUTTON_PRESS)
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
//  Description: 更新 USB 输入插入状态
//  Param      : None
//  Return     : None
//  Others     : 通过 BMS_IO_USB_IS_PRESENT() 读取 USB 检测状态；
//               将检测结果同步至 System.logic.usb_present；
//               供 BMS、电源通路及负载切换逻辑使用
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void usb_in_event(void)
{
    static bool last_usb    = false;
    static bool display_flg = false;
    static timer_base_t _timer = {0};
    /* 同步 USB 输入检测状态。 */
    System.logic.usb_present = BMS_IO_USB_IS_PRESENT();

    if(last_usb != System.logic.usb_present)
    {
        
        display_flg = true;
        last_usb    = System.logic.usb_present;
    }

    if(display_flg)
    {
        if(timer_base_Count(&_timer) > 20)
        {
            System.logic.display_flg = true;
            display_flg = false;
        }
    }
    else
    {
        timer_base_Rst(&_timer);
    }

}

/*******************************************************************************
//  Function   : app_dev_limit
//  Description: 根据电池 SOC 限制风扇档位及雾化功能
//  Param      : None
//  Return     : None
//  Others     : SOC 低于 10.5% 时关闭风扇及雾化；
//               SOC 处于 10.5%～30.5% 时关闭雾化；
//               同时将风扇 4/5 档限制为 3 档；
//               SOC 不低于 30.5% 时不执行额外档位限制；
//               本函数仅修改应用层目标运行模式
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void app_dev_static_curr_adjust(void)
{
	static timer_base_t _timer = {0};
	static uint32_t Cnt = 0;
	static double last_current_ma; 
	double diff_current_ma;
	
	if(!timer_base_Timing(&_timer,SAMPLE_ACCUM_COUNT))return;
	
	diff_current_ma = last_current_ma - bms_battery.current_ma;
	last_current_ma = bms_battery.current_ma;
	diff_current_ma = diff_current_ma < 0.0 ? -diff_current_ma : diff_current_ma;
	
	if((System.logic.mist_mode   == MIST_MODE_CLOSE)
	&& (System.logic.fan_mode    == FAN_MODE_0)
	&& (System.logic.usb_present == false || (System.logic.usb_present && System.io_real.bit.vin_ctrl))
	&& (bms_battery.current_ma < -100)
	&& (diff_current_ma < 50))
	{
		Cnt++;
        /* 检查突降事件对应的计时状态。 */
        if (Cnt >= 10)
        {
			/* 根据当前 ADC、电池电压及补偿参数校准电流采样。 */
			if(aip650e.ctrl.bit.brightness == BRIGHTNESS_7_LEVEL)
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
		Cnt = 0;
    }
}

/*******************************************************************************
//  Function   : app_dev_limit
//  Description: 根据电池 SOC 限制风扇档位及雾化功能
//  Param      : None
//  Return     : None
//  Others     : SOC 低于 10.5% 时关闭风扇及雾化；
//               SOC 处于 10.5%～30.5% 时关闭雾化；
//               同时将风扇 4/5 档限制为 3 档；
//               SOC 不低于 30.5% 时不执行额外档位限制；
//               本函数仅修改应用层目标运行模式
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void app_dev_limit(void)
{
	static timer_base_t _timer = {0};
	
    /* 电池 SOC 低于 0.5% 时关闭风扇及雾化。 */
    if (bms_battery.soc_info.soc < 0.5 || System.logic.limit_update)
    {
        System.logic.mist_mode = MIST_MODE_CLOSE;
        System.logic.fan_mode  = FAN_MODE_0;
    }
	
	if(!timer_base_Timing(&_timer,SAMPLE_ACCUM_COUNT))return;
	
	if((System.logic.power == false || bms_battery.current_ma > 50) && bms_battery.soc_Init)
	{
		System.logic.limit_update = false;
	}
	
	if(bms_battery.voltage_v < 3.10)
	{
		System.logic.limit_update = true;
	}
	
}

/*******************************************************************************
//  Function   : app_logic_fault
//  Description: 根据锁存保护故障执行设备负载联锁控制
//  Param      : None
//  Return     : None
//  Others     : 检查电池低压、过流及高温锁存保护标志；
//               任意保护故障有效时关闭风扇及雾化目标模式；
//               不直接清除保护故障锁存标志；
//               保护恢复及锁存清除由保护管理模块负责
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void app_logic_fault(void)
{
    static bool soc_forced = false;
	static bool last_hold_batteryLow,last_real_batteryLow;
	static uint32_t batteryLow_Cnt;
    /*
     * 当电池低压、负载过流或温度过高保护锁存时，
     * 禁止风扇及雾化负载继续运行。
     */
    if (System.fault_hold.bit.batteryLow 
	||  System.fault_hold.bit.currentHigh 
	||  System.fault_hold.bit.tempHigh)
    {
        /* 强制关闭风扇及雾化目标模式。 */
        System.logic.fan_mode  = FAN_MODE_0;
        System.logic.mist_mode = MIST_MODE_CLOSE;
    }
	

	
	if(!System.fault_hold.bit.batteryLow)	
	{
		if(last_hold_batteryLow 
		&& batteryLow_Cnt > 2000
		&& bms_battery.soc_info.static_soc > 10.0)
		{
			bms_battery.soc_Init      = false;
			System.logic.limit_update = false;
		}
		
	}
	
	if(System.fault_real.bit.batteryLow && !last_real_batteryLow)
	{
		batteryLow_Cnt = 0;
	}
	else if(System.fault_real.bit.batteryLow)
	{
		batteryLow_Cnt++;
	}
	
	 /* 欠压锁存期间仅强制设置一次；初始化未完成时持续重试。 */
    if (System.fault_hold.bit.batteryLow 
	 && bms_battery.soc_info.soc > 0.49f
	 && batteryLow_Cnt < 2000)
    {
        if (!soc_forced)
        {
            soc_forced = bms_soc_force_set(&bms_battery, 0.49f);
        }
    }
    else
    {
        /* 故障解除后允许下一次欠压重新校正 SOC。 */
        soc_forced = false;
    }
	
	
	last_hold_batteryLow = System.fault_hold.bit.batteryLow;
	last_real_batteryLow = System.fault_real.bit.batteryLow;
}


/*******************************************************************************
//  Function   : app_dev_logic
//  Description: 管理设备电源状态、运行时间及负载输出
//  Param      : None
//  Return     : None
//  Others     : 关机时关闭目标负载并累计关机时间；
//               开机时累计运行时间及风扇、雾化功能使用时间；
//               检测电源状态变化并重置相关计数及工作模式；
//               雾化累计运行达到 40 分钟时关闭雾化功能；
//               临时负载关闭标志有效时优先关闭实际负载输出；
//               最后同步上一次电源状态
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void app_dev_logic(void)
{
    if (System.logic.power == 0)
    {
        /* 设备关机时关闭风扇及雾化目标模式。 */
        System.logic.fan_mode  = FAN_MODE_0;
        System.logic.mist_mode = MIST_MODE_CLOSE;

        /* 累计设备连续关机时间。 */
        System.logic.offTimes++;

        /* 检测设备由开机切换至关机。 */
        if (System.logic.lastpower != System.logic.power)
        {
            /* 重新开始统计连续开关机时间。 */
            System.logic.offTimes = 0U;
            System.logic.onTimes  = 0U;
        }
    }
    else
    {
        /* 累计设备连续开机时间。 */
        System.logic.onTimes++;

        /* 检测设备由关机切换至开机。 */
        if (System.logic.lastpower != System.logic.power)
        {
            /* 初始化设备本次开机的目标工作模式。 */
            System.logic.fan_mode  = FAN_MODE_0;
            System.logic.fan_dir   = 0U;
            System.logic.mist_mode = MIST_MODE_CLOSE;

            /* 清除本次运行统计计时。 */
            System.logic.offTimes  = 0U;
            System.logic.onTimes   = 0U;
            System.logic.fanTimes  = 0U;
            System.logic.mistTimes = 0U;

            /* 请求更新显示状态。 */
            System.logic.display_flg     = true;
            if(bms_battery.soc_Init)
            {
                System.logic.display_soc_flg = true;
            }

        }

        /* 风扇目标档位不为关闭时，累计风扇运行时间。 */
        if (System.logic.fan_mode != FAN_MODE_0)
        {
            System.logic.fanTimes++;
        }

        /*
         * 雾化 PWM 占空比非零时，
         * 累计雾化实际工作时间。
         */
        if (System.logic.mist_duty != 0)
        {
            System.logic.mistTimes++;

            /* 雾化累计工作达到 40 分钟时关闭雾化。 */
            if (System.logic.mistTimes >= 60000 * 40)
            {
                System.logic.mist_mode = MIST_MODE_CLOSE;
            }
        }
    }


    /*
     * 同步实际负载运行模式。
     *
     * 临时关闭标志有效时，
     * 优先关闭风扇及雾化输出，不修改应用层目标模式。
     */
    if (System.logic.load_close_flg)
    {
        fan_set_speedmode(FAN_MODE_0);
        app_mist_setMode(MIST_MODE_CLOSE);
    }
    else
    {
        /* 根据应用层目标模式更新风扇及雾化输出。 */
        fan_set_speedmode(System.logic.fan_mode);
        app_mist_setMode(System.logic.mist_mode);
    }

    /* 更新上一次设备电源状态。 */
    System.logic.lastpower = System.logic.power;
}


/*******************************************************************************
//  Function   : app_logic_1ms_task
//  Description: 执行应用层设备 1ms 周期控制任务
//  Param      : None
//  Return     : None
//  Others     : 更新风扇及雾化按键事件；
//               初始化完成后处理风扇档位及雾化模式切换；
//               更新设备电源及 USB 插入状态；
//               根据 SOC 及保护锁存状态执行负载限制；
//               参数恢复完成后同步设备运行模式及计时；
//               检测运行参数变化并保存至 Flash
//  Author     : 陈亮 2026-06-06
*******************************************************************************/
void app_logic_1ms_task(void)
{
    /* 更新风扇及雾化按键事件。 */
    button_event_Update(BUTTON_ITEM_FAN, 2000);
    button_event_Update(BUTTON_ITEM_MIST, 2000);

    /*
     * 系统启动初始化完成后，
     * 才允许处理风扇及雾化按键事件。
     */
    if (System.logic.save_flg)
    {
        /* 处理风扇按键事件。 */
        btn_fan_event(botton_getEvent(BUTTON_ITEM_FAN), 200);

        /* 处理雾化按键事件。 */
        btn_mist_event(botton_getEvent(BUTTON_ITEM_MIST), 200);
    }

    /* 根据电源键状态更新设备电源标志。 */
    btn_power_event();

    /* 更新 USB 插入检测状态。 */
    usb_in_event();

    /* 根据当前 SOC 执行风扇及雾化功能限制。 */
    app_dev_limit();

    /* 根据锁存保护故障执行负载联锁控制。 */
    app_logic_fault();
	
	app_dev_static_curr_adjust();

    /*
     * 系统启动初始化完成后，
     * 更新设备目标模式、运行计时及持久化参数。
     */
    if (System.logic.save_flg)
    {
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
//               当电压下降超过 2V 时标记突降事件；
//               设备开机且风扇档位不低于 3 档时重置 PWM 渐变；
//               未检测到突降时复位事件计时器；
//               突降标志在每次调用时根据电压变化重新计算
//  Author     : Chen Liang 2026-10-30
*******************************************************************************/
static void fan_usb_drop_check(void)
{
    static double last_usb_v = 0.0;
    static bool boost_flg = false;
    static timer_base_t _timer_boost = {0};

    /* 判断 USB 输入电压相邻两次读取值是否下降超过 2V。 */
    boost_flg = (last_usb_v - bms_battery.usb_in_v) > 2.0;

    /* 保存当前 USB 电压，供下一次检测使用。 */
    last_usb_v = bms_battery.usb_in_v;

    if (boost_flg == false)
    {
        /* 未发生突降时复位事件计时器。 */
        timer_base_Rst(&_timer_boost);
    }
    else
    {
        /* 检查突降事件对应的计时状态。 */
        if (timer_base_Count(&_timer_boost) > 200U)
        {
            boost_flg = false;
        }
    }

    /*
     * 当设备处于开机状态且风扇运行档位不低于 3 档时，
     * USB 输入电压突降触发 PWM 渐变重新启动。
     */
    if (boost_flg && System.logic.power && (System.logic.fan_mode >= FAN_MODE_3))
    {
        fan_pwm_ramp_rst();
    }
}


/* Variables ---------------------------------------------------------------------------------------------------------*/

/**
 * @brief 电机 ADC 差分滑动窗口实例
 * @note  保存相邻采样差分值、窗口累计值、循环写入索引、
 *        有效采样数量及最近一次 ADC 采样基准。
 */
motor_diff_t fan_curr_diff;


/*******************************************************************************
//  Function   : motor_diff_rst
//  Description: 复位电机 ADC 采样差分滑动窗口
//  Param      : None
//  Return     : None
//  Others     : 清除窗口有效采样数量、差分累计值及写入索引；
//               读取当前电机 ADC 采样序号及采样值作为新基准；
//               不清空滑动窗口数组；
//               后续新采样将逐步重新填满差分窗口
//  Author     : Chen Liang 2026-11-17
*******************************************************************************/
void motor_diff_rst()
{
    /* 清除窗口累计状态。 */
    fan_curr_diff.count = 0;
    fan_curr_diff.sum   = 0;
    fan_curr_diff.index = 0;

    /* 记录当前 ADC 采样序号及采样值。 */
    fan_curr_diff.lastSeq = get_motor_seq();
    fan_curr_diff.lastVal = get_motor_val();
}


/*******************************************************************************
//  Function   : motor_diff_update
//  Description: 更新电机 ADC 差分滑动窗口并返回累计差分
//  Param      : None
//  Return     : 满窗口差分累计值，窗口未填满时返回 0
//  Others     : 仅在电机 ADC 采样序号变化时处理新数据；
//               计算当前采样值与上一次采样值的有符号差分；
//               窗口未满时直接累计差分值；
//               窗口已满时移除最旧差分并加入最新差分；
//               通过循环索引更新窗口数据；
//               累计值为负表示窗口内 ADC 采样值整体下降
//  Author     : Chen Liang 2026-11-17
*******************************************************************************/
int motor_diff_update()
{
    int diff;

    /* 仅在采样序号发生变化时处理新 ADC 数据。 */
    if (fan_curr_diff.lastSeq != get_motor_seq())
    {
        uint16_t val = get_motor_val();

        /* 更新最近一次处理的 ADC 采样序号。 */
        fan_curr_diff.lastSeq = get_motor_seq();

        /* 计算当前采样值与上一次采样值之间的差分。 */
        diff = val - fan_curr_diff.lastVal;

        if (fan_curr_diff.count < MOTOR_DIFF_WINDOW_MAX)
        {
            /* 窗口未满时增加有效样本数量并累计差分。 */
            fan_curr_diff.count++;
            fan_curr_diff.sum += diff;
        }
        else
        {
            /* 窗口已满时移除最旧差分，再累加本次差分。 */
            fan_curr_diff.sum -= fan_curr_diff.window[fan_curr_diff.index];
            fan_curr_diff.sum += diff;
        }

        /* 将本次差分写入循环缓存。 */
        fan_curr_diff.window[fan_curr_diff.index] = diff;

        /* 更新循环写入索引。 */
        fan_curr_diff.index++;
        fan_curr_diff.index %= MOTOR_DIFF_WINDOW_MAX;

        /* 保存本次 ADC 采样值。 */
        fan_curr_diff.lastVal = val;
    }

    /* 窗口未填满时不返回有效累计结果。 */
    if (fan_curr_diff.count < MOTOR_DIFF_WINDOW_MAX)
    {
        return 0;
    }

    /* 返回当前窗口内的差分累计值。 */
    return fan_curr_diff.sum;
}


/*******************************************************************************
//  Function   : fan_step_fault_handle
//  Description: 根据电机 ADC 差分检测风扇电流突降异常
//  Param      : None
//  Return     : None
//  Others     : 更新电机 ADC 差分滑动窗口；
//               风扇关闭时清除突降故障及恢复计时器；
//               风扇 PWM 达到目标值后进行异常检测；
//               根据雾化运行状态选择不同的故障及恢复阈值；
//               检测到电流突降时置位故障并重置 PWM 渐变；
//               差分持续处于恢复区间超过 5s 时清除故障
//  Author     : Chen Liang 2026-11-17
*******************************************************************************/
static void fan_step_fault_handle()
{
    static timer_base_t _fault_timer    = {0};
    static timer_base_t _recovery_timer = {0};

    /* 更新系统状态中用于判断风扇电流突降的差分累计值。 */
    System.fan_curr_diff = motor_diff_update();

    if (fan.mode == FAN_MODE_0)
    {
        /* 风扇关闭时清除突降故障及相关计时。 */
        System.err.bit.fan_step_err = 0;

        timer_base_Rst(&_fault_timer);
        timer_base_Rst(&_recovery_timer);
    }
    else
    {
        /*
         * 仅在风扇 PWM 渐变完成且实际 PWM 达到目标值时，
         * 执行电机 ADC 差分故障检测。
         */
        if (fan.ramp.realPwm == fan.ramp.tagrtPwm)
        {
            bool recovery_flg = 0;
            bool fault_flg    = 0;

            /*
             * 雾化开启时采用较宽的差分恢复区间，
             * 避免雾化负载引入的采样波动导致误判。
             */
            if (System.logic.mist_duty)
            {
                recovery_flg = System.fan_curr_diff < 18 && System.fan_curr_diff > -18;
                fault_flg    = System.fan_curr_diff < -28;
            }
            else
            {
                recovery_flg = System.fan_curr_diff < 10 && System.fan_curr_diff > -10;
                fault_flg    = System.fan_curr_diff < -20;
            }

            /*
             * 检测到电机 ADC 快速下降时，
             * 置位风扇突降故障并重新启动 PWM 渐变。
             */
            if (fault_flg)
            {
                System.err.bit.fan_step_err = 1;
                fan_pwm_ramp_rst();
            }

            /*
             * 差分持续处于恢复范围超过 5s 时，
             * 自动清除风扇突降故障。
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
//  Description: 检测风扇运行采样异常及故障恢复
//  Param      : None
//  Return     : None
//  Others     : 风扇关闭时清除运行故障及相关计时器；
//               风扇运行期间持续检查电机 ADC 采样值；
//               采样值低于 2 且持续超过 5s 时置位故障；
//               采样恢复到不低于 2 并持续超过 5s 时清除故障；
//               故障与恢复使用独立计时器
//  Author     : Chen Liang 2026-11-17
*******************************************************************************/
static void fan_run_fault_check()
{
    static timer_base_t _fault_timer    = {0};
    static timer_base_t _recovery_timer = {0};

    if (fan.mode == FAN_MODE_0)
    {
        /* 风扇关闭时清除运行故障及相关计时器。 */
        System.err.bit.fan_err = 0;

        timer_base_Rst(&_fault_timer);
        timer_base_Rst(&_recovery_timer);
    }
    else
    {
        /* 电机 ADC 采样值低于阈值时累计故障持续时间。 */
        if (get_motor_val() < 2)
        {
            if (timer_base_Count(&_fault_timer) > 5000U)
            {
                System.err.bit.fan_err = 1;
            }

            /* 异常持续期间重新累计恢复时间。 */
            timer_base_Rst(&_recovery_timer);
        }
        else
        {
            /* 采样值恢复正常后累计故障恢复时间。 */
            if (timer_base_Count(&_recovery_timer) > 5000U)
            {
                System.err.bit.fan_err = 0;
            }

            /* 采样正常期间重新累计故障判断时间。 */
            timer_base_Rst(&_fault_timer);
        }
    }
}


/*******************************************************************************
//  Function   : charge_exti_load_handle
//  Description: 检测 USB 与 VIN 控制状态变化并临时关闭负载
//  Param      : None
//  Return     : None
//  Others     : 根据 USB 插入状态及 VIN 控制状态生成组合条件；
//               当组合条件从 true 变为 false 时触发临时负载关闭；
//               临时关闭标志保持超过 500ms 后自动清除；
//               实际负载关闭由 app_dev_logic() 执行；
//               不直接操作 VIN 控制引脚
//  Author     : Chen Liang 2026-10-30
*******************************************************************************/
void charge_exti_load_handle()
{
    /*
     * USB 已插入且 VIN 控制状态为 false 时，
     * 组合条件成立。
     */
    bool charge_flg = System.logic.usb_present && (System.io_real.bit.vin_ctrl == false);

    static bool last_flg       = false;
    static timer_base_t _timer = {0};

    /* 检测组合条件由成立变为不成立的下降沿。 */
    if (!charge_flg && (last_flg != charge_flg))
    {
        /* 请求临时关闭风扇及雾化负载。 */
        System.logic.load_close_flg = true;

        /* 开始累计临时负载关闭时间。 */
        timer_base_Rst(&_timer);
    }

    /*
     * 临时负载关闭标志有效时，
     * 保持超过 500ms 后自动撤销关闭请求。
     */
    if (System.logic.load_close_flg)
    {
        if (timer_base_Count(&_timer) > 500U)
        {
            System.logic.load_close_flg = false;
        }
    }

    /* 保存组合条件，供下一次检测状态变化。 */
    last_flg = charge_flg;
}


/*******************************************************************************
//  Function   : app_logic_load
//  Description: 执行风扇运行异常及电源切换负载检测
//  Param      : None
//  Return     : None
//  Others     : 检测风扇运行采样值异常及故障恢复；
//               通过 ADC 差分窗口检测风扇电流突降；
//               检测 USB 输入电压突降并复位风扇 PWM 渐变；
//               检测 USB 与 VIN 状态变化并处理临时负载关闭；
//               本函数由系统主循环持续调用，不受 1ms 周期限制
//  Author     : Chen Liang 2026-10-30
*******************************************************************************/
void app_logic_load(void)
{
    /* 检测风扇运行异常及故障恢复。 */
    fan_run_fault_check();

    /* 检测风扇 ADC 差分突降异常。 */
    fan_step_fault_handle();

    /* 检测 USB 输入电压突降并处理风扇 PWM 渐变。 */
    fan_usb_drop_check();

    /* 检测 USB/VIN 状态变化并处理临时负载关闭。 */
    charge_exti_load_handle();
}
