
/**
 ***********************************************************************************************************************
 * @file    app_display.c
 * @brief   AiP650E 显示管理，实现风机档位、SOC、电池故障、OTA 及亮度控制
 * @author  Leo Chen
 * @version 1.0.0
 * @date    2026-10-21
 ***********************************************************************************************************************
 * @note
 *         1. APP_PROJECT 支持风机档位、电池 SOC 和功能图标显示。
 *         2. BOOT_PROJECT 支持 Bootloader OTA 升级状态显示。
 *         3. 使用 DIG1、DIG2 段码表转换数字和字符。
 *         4. 使用 DIG3 控制风机、雾化、百分比及制冷图标。
 *         5. 根据系统运行状态管理显示内容及亮度。
 *         6. 支持休眠唤醒后的快速强制刷新。
 *         7. 使用故障队列记录有效故障的发生顺序。
 *         8. 周期性强制刷新 AiP650E 控制寄存器和显示 RAM。
 ***********************************************************************************************************************
 * @copyright Copyright (c) 1999-2025 ShenZhen H&T Control Technology Co., Ltd. All rights reserved.
 ***********************************************************************************************************************
 */

/* Includes ----------------------------------------------------------------------------------------------------------*/

#include "app_display.h"
#include "timer_base.h"
#include "app_factory_test.h"

#ifdef APP_PROJECT
#include "app_system.h"
#include "app_bms.h"
#include "button.h"
#include "sleep.h"
#endif

#ifdef BOOT_PROJECT
#include "param.h"
#endif


/* Macro -------------------------------------------------------------------------------------------------------------*/

/** 数字显示无效索引，用于关闭对应数码管 */
#define APP_DISPLAY_NUM_BLANK               0xFFU

/** 显示控制寄存器及显示 RAM 强制刷新周期，单位 ms */
#define APP_DISPLAY_REFRESH_TIME_MS         1000U

/** 快速刷新间隔预留参数，单位 ms，当前尚未直接使用 */
#define APP_DISPLAY_FAST_REFRESH_TIME_MS    20U

/** OTA 升级状态显示切换周期，单位 ms */
#define APP_DISPLAY_BOOT_SWITCH_MS          500U


/* Variables ---------------------------------------------------------------------------------------------------------*/

/**
 * @brief AiP650E 显示驱动实例
 * @note  默认使用七段显示模式、4 级亮度并开启显示输出。
 *
 *        ctrl : 显示控制参数；
 *        show : COM1～COM4 显示段码缓存。
 */
aip650e_t aip650e =
{
    .ctrl =
    {
        .bit =
        {
            .segment        = AIP650_7_SEGMENT,
            .brightness     = BRIGHTNESS_4_LEVEL,
            .sleeping       = false,
            .displayEnabled = true
        }
    },

    .show = {0xFFU, 0xFFU, 0xFFU, 0xFFU}
};

/** 应用层数字及功能图标显示缓存 */
app_display_t display;


/* Private constants ------------------------------------------------------------------------------------------------*/

/**
 * @brief DIG1 数字及字符段码表
 * @note  索引 0～9  对应数字 0～9；
 *        索引 10～16 对应字符 F、U、P、d、n、E、r。
 *
 *        SEG1_A～SEG1_G 对应 DIG1 的硬件段线映射。
 */
static const uint8_t aip650e_seglist1[] =
{
    SEG1_A | SEG1_B | SEG1_C | SEG1_D | SEG1_E | SEG1_F,          /**< 0 */
    SEG1_B | SEG1_C,                                              /**< 1 */
    SEG1_A | SEG1_B | SEG1_D | SEG1_E | SEG1_G,                   /**< 2 */
    SEG1_A | SEG1_B | SEG1_C | SEG1_D | SEG1_G,                   /**< 3 */
    SEG1_B | SEG1_C | SEG1_F | SEG1_G,                            /**< 4 */
    SEG1_A | SEG1_C | SEG1_D | SEG1_F | SEG1_G,                   /**< 5 */
    SEG1_A | SEG1_C | SEG1_D | SEG1_E | SEG1_F | SEG1_G,          /**< 6 */
    SEG1_A | SEG1_B | SEG1_C,                                     /**< 7 */
    SEG1_A | SEG1_B | SEG1_C | SEG1_D | SEG1_E | SEG1_F | SEG1_G, /**< 8 */
    SEG1_A | SEG1_B | SEG1_C | SEG1_D | SEG1_F | SEG1_G,          /**< 9 */
    SEG1_A | SEG1_F | SEG1_G | SEG1_E,                            /**< F */
    SEG1_B | SEG1_C | SEG1_D | SEG1_E | SEG1_F,                   /**< U */
    SEG1_A | SEG1_B | SEG1_E | SEG1_F | SEG1_G,                   /**< P */
    SEG1_B | SEG1_C | SEG1_D | SEG1_E | SEG1_G,                   /**< d */
    SEG1_C | SEG1_E | SEG1_G,                                     /**< n */
    SEG1_A | SEG1_D | SEG1_E | SEG1_F | SEG1_G,                   /**< E */
    SEG1_E | SEG1_G                                               /**< r */
};


/**
 * @brief DIG2 数字及字符段码表
 * @note  索引定义与 DIG1 一致。
 *        使用 DIG2 对应的硬件段线映射。
 */
static const uint8_t aip650e_seglist2[] =
{
    SEG2_A | SEG2_B | SEG2_C | SEG2_D | SEG2_E | SEG2_F,          /**< 0 */
    SEG2_B | SEG2_C,                                              /**< 1 */
    SEG2_A | SEG2_B | SEG2_D | SEG2_E | SEG2_G,                   /**< 2 */
    SEG2_A | SEG2_B | SEG2_C | SEG2_D | SEG2_G,                   /**< 3 */
    SEG2_B | SEG2_C | SEG2_F | SEG2_G,                            /**< 4 */
    SEG2_A | SEG2_C | SEG2_D | SEG2_F | SEG2_G,                   /**< 5 */
    SEG2_A | SEG2_C | SEG2_D | SEG2_E | SEG2_F | SEG2_G,          /**< 6 */
    SEG2_A | SEG2_B | SEG2_C,                                     /**< 7 */
    SEG2_A | SEG2_B | SEG2_C | SEG2_D | SEG2_E | SEG2_F | SEG2_G, /**< 8 */
    SEG2_A | SEG2_B | SEG2_C | SEG2_D | SEG2_F | SEG2_G,          /**< 9 */
    SEG2_A | SEG2_F | SEG2_G | SEG2_E,                            /**< F */
    SEG2_B | SEG2_C | SEG2_D | SEG2_E | SEG2_F,                   /**< U */
    SEG2_A | SEG2_B | SEG2_E | SEG2_F | SEG2_G,                   /**< P */
    SEG2_B | SEG2_C | SEG2_D | SEG2_E | SEG2_G,                   /**< d */
    SEG2_C | SEG2_E | SEG2_G,                                     /**< n */
    SEG2_A | SEG2_D | SEG2_E | SEG2_F | SEG2_G,                   /**< E */
    SEG2_E | SEG2_G                                               /**< r */
};


/* Private functions -------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : app_display_dev
//  Description: 同步应用层显示缓存与 AiP650E 硬件状态
//  Param      : None
//  Return     : None
//  Others     : 更新发生变化的显示段码及控制寄存器；
//               正常情况下每 1000ms 强制刷新全部 COM 显示 RAM；
//               APP 工程中 sleep_fast_display 非零时立即强制刷新；
//               每次快速刷新后递减一次快速刷新计数；
//               强制刷新后重新开始正常刷新周期
//  Author     : Chen Liang 2026-10-22
*******************************************************************************/
static void app_display_dev(void)
{
    static timer_base_t _time = {0};
    uint8_t i;

    /* 同步发生变化的显示段码。 */
    (void)aip650_write_segments(aip650e.show);

    /* 显示控制参数变化时重新写入控制寄存器。 */
    if (aip650_ctrl_data() != aip650e.ctrl.data)
    {
        (void)aip650_WriteControl(&aip650e.ctrl);
    }

    /*
     * 判断是否需要执行强制刷新：
     * 1. 正常刷新周期达到 1000ms；
     * 2. APP 工程存在快速刷新请求。
     */
#ifdef APP_PROJECT
    if (timer_base_Count(&_time) >= APP_DISPLAY_REFRESH_TIME_MS || System.logic.sleep_fast_display)
#else
    if (timer_base_Count(&_time) >= APP_DISPLAY_REFRESH_TIME_MS)
#endif
    {
#ifdef APP_PROJECT
        /* 快速刷新完成后递减剩余刷新次数。 */
        if (System.logic.sleep_fast_display){System.logic.sleep_fast_display--;}
#endif

        /* 强制更新显示控制寄存器。 */
        (void)aip650_WriteControl(&aip650e.ctrl);

        /* 逐一强制写入所有 COM 显示段码。 */
        for (i = 0U; i < AIP650E_COM_COUNT; i++)
        {
            (void)aip650_write_digit(i, aip650e.show[i]);
        }

        /* 重置强制刷新计时器。 */
        timer_base_Rst(&_time);
    }
}


/*******************************************************************************
//  Function   : app_display_convert
//  Description: 将数字、字符及功能图标转换为 AiP650E 段码
//  Param      : None
//  Return     : None
//  Others     : DIG1、DIG2 根据索引查找对应段码；
//               无效索引使用空白段码；
//               DIG4 控制独立百位数字 1；
//               DIG3 控制雾化、风机、百分比及制冷图标
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
static void app_display_convert(void)
{
    /* DIG1 数字及字符段码。 */
    aip650e.show[0] =
        display.bit.showNum[1] >= sizeof(aip650e_seglist1)
        ? 0U : aip650e_seglist1[display.bit.showNum[1]];

    /* DIG2 数字及字符段码。 */
    aip650e.show[1] =
        display.bit.showNum[2] >= sizeof(aip650e_seglist2)
        ? 0U : aip650e_seglist2[display.bit.showNum[2]];

    /* DIG4 独立百位数字。 */
    aip650e.show[3] = display.bit.showNum[0] == 1U ? 0x03U : 0U;

    /* 清除 DIG3 图标缓存。 */
    aip650e.show[2] = 0U;

    /* Bit0：雾化图标。 */
    aip650e.show[2] |= ((display.bit.mist != 0U)) << 0;

    /* Bit1：风机图标。 */
    aip650e.show[2] |= ((display.bit.fanIcon != 0U)) << 1;

    /* Bit2：百分比图标。 */
    aip650e.show[2] |= ((display.bit.percentageIcon != 0U)) << 2;

    /* Bit3～Bit5：制冷图标。 */
    aip650e.show[2] |= (display.bit.cooling & 0x07U) << 3;
}


/*******************************************************************************
//  Function   : app_display_showNum
//  Description: 将指定数值写入数字显示缓存
//  Param      : num       - 待显示数字，范围 0～199
//               IsDisplay - 数字显示使能标志
//  Return     : None
//  Others     : 支持 0～199 的数字显示；
//               数值不小于 100 时启用独立百位；
//               数值小于 10 时隐藏十位；
//               禁止显示或数值无效时清空全部数字
//  Author     : Chen Liang 2026-10-23
*******************************************************************************/
static void app_display_showNum(uint8_t num, bool IsDisplay)
{
    if (IsDisplay && (num <= 199U))
    {
        /* 百位数字。 */
        display.bit.showNum[0] = (num >= 100U);

        /* 十位数字，小于 10 时不显示前导零。 */
        display.bit.showNum[1] = num >= 10U ? (num / 10U) % 10U : APP_DISPLAY_NUM_BLANK;

        /* 个位数字。 */
        display.bit.showNum[2] = num % 10U;
    }
    else
    {
        /* 关闭所有数字。 */
        display.bit.showNum[0] = 0U;
        display.bit.showNum[1] = APP_DISPLAY_NUM_BLANK;
        display.bit.showNum[2] = APP_DISPLAY_NUM_BLANK;
    }
}


#ifdef APP_PROJECT

/* Application display logic -----------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : app_display_fanmode
//  Description: 设置风机档位显示
//  Param      : fanmode - 待显示的风机档位
//  Return     : None
//  Others     : DIG1 显示 F；
//               DIG2 显示对应档位数字；
//               关闭独立百位数字
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_fanmode(uint8_t fanmode)
{
    display.bit.showNum[0] = 0U;
    display.bit.showNum[1] = 10U;
    display.bit.showNum[2] = fanmode % 10U;
}


/*******************************************************************************
//  Function   : power_off_charging_detection
//  Description: 判断设备关机充电显示条件
//  Param      : None
//  Return     : true=满足条件，false=不满足条件
//  Others     : 系统处于关机状态；
//               SOC 已经完成初始化；
//               USB 已插入且电池处于充电或充满状态；
//               仅返回显示条件判断结果
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static bool power_off_charging_detection(void)
{
    if (System.logic.power == false
    &&  bms_battery.soc_Init
    &&  System.logic.usb_present
    && ((bms_battery.state == BAT_STATE_FULL) || (bms_battery.state == BAT_STATE_CHARGING)))
    {
        return true;
    }

    return false;
}


/*******************************************************************************
//  Function   : power_off_low_battery_detection
//  Description: 判断开机低电量及负载限制提示条件
//  Param      : None
//  Return     : true=满足条件，false=不满足条件
//  Others     : 设备必须处于开机状态；
//               SOC 低于 APP_LOGIC_CLOSE_LOADER_SOC，
//               或 limit_update 标志有效时返回 true；
//               不修改实际保护及负载控制状态
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static bool power_off_low_battery_detection(void)
{
    if (System.logic.power == 1
    && (bms_battery.soc_info.soc < APP_LOGIC_CLOSE_LOADER_SOC || System.logic.limit_update))
    {
        return true;
    }

    return false;
}


/*******************************************************************************
//  Function   : app_display_func
//  Description: 更新风机档位及功能图标显示
//  Param      : None
//  Return     : None
//  Others     : 根据当前风机模式显示 F0～F5；
//               根据风机及雾化运行状态更新图标；
//               关闭 SOC 百分比图标；
//               不负责设置显示亮度
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_func(void)
{
    /* 更新功能图标状态。 */
    display.bit.percentageIcon = false;
    display.bit.fanIcon        = true;
    display.bit.mist           = (System.logic.mist_duty != 0U) || (System.logic.mist_mode == MIST_MODE_CONTINUE);

    /* 更新风机档位数字。 */
    if (System.logic.fan_mode > FAN_MODE_0 && System.logic.fan_mode < FAN_MODE_TYPE_NUM)
    {
        app_display_fanmode(FAN_MODE_TYPE_NUM - System.logic.fan_mode);
    }
    else
    {
        app_display_fanmode(FAN_MODE_0);
    }
	

	display.bit.cooling = 0U;
	
}


/*******************************************************************************
//  Function   : app_display_soc
//  Description: 更新电池 SOC 数字及百分比图标
//  Param      : None
//  Return     : None
//  Others     : 将 SOC 四舍五入后写入数字显示缓存；
//               关闭风机、雾化和制冷图标；
//               仅保留 SOC 数字及百分比图标；
//               本函数不判断是否允许显示 SOC
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_soc(void)
{
    /* 关闭其他功能图标。 */
    display.bit.fanIcon = false;
    display.bit.mist    = false;
    display.bit.cooling = 0U;

    /* 更新 SOC 数字及百分比图标。 */
    app_display_showNum(bms_battery.soc_info.soc + 0.5, true);

    display.bit.percentageIcon = true;
}


/*******************************************************************************
//  Function   : app_display_close
//  Description: 清除数字及全部功能图标显示
//  Param      : None
//  Return     : None
//  Others     : 关闭风机、雾化、制冷及百分比图标；
//               清空数码管数字缓存；
//               不修改 AiP650E 显示使能及亮度配置
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_close(void)
{
    display.bit.fanIcon        = false;
    display.bit.mist           = false;
    display.bit.cooling        = 0U;
    display.bit.percentageIcon = false;

    /* 清空数字显示。 */
    app_display_showNum(0U, false);
}

/*******************************************************************************
//  Function   : app_display_close
//  Description: 清除数字及全部功能图标显示
//  Param      : None
//  Return     : None
//  Others     : 关闭风机、雾化、制冷及百分比图标；
//               清空数码管数字缓存；
//               不修改 AiP650E 显示使能及亮度配置
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_factory_test(void)
{
	static timer_base_t _timer = {0};
	if(!factory_test.enter_flg)
	{
		timer_base_Rst(&_timer);
		return;
	}

	display.bit.percentageIcon = false;
    display.bit.fanIcon        = true;
    display.bit.mist           = (System.logic.mist_duty != 0U) || (factory_test.mist_mode == MIST_MODE_CONTINUE);

    /* 更新风机档位数字。 */
    if (factory_test.fan_mode > FAN_MODE_0 && factory_test.fan_mode < FAN_MODE_TYPE_NUM)
    {
        app_display_fanmode(FAN_MODE_TYPE_NUM - factory_test.fan_mode);
    }
    else
    {
        app_display_fanmode(FAN_MODE_0);
    }
	
	
	switch(factory_test.result)
	{
		case FACTORY_RESULT_WAIT:
			display.bit.cooling = 2U;
			if (timer_base_Count(&_timer) > 500)
			{
				display.bit.cooling = 0U;
				if (timer_base_Count(&_timer) > 1000)
				{
					timer_base_Rst(&_timer);
				}
			}
			
		break;
			
		case FACTORY_RESULT_FAULT:
			display.bit.cooling = 1U;
		break;
			
		case FACTORY_RESULT_PASS:
			display.bit.cooling = 2U;
		break;
	}

}

/*******************************************************************************
//  Function   : app_display_logic
//  Description: 根据设备运行状态选择显示内容并管理亮度
//  Param      : None
//  Return     : None
//  Others     : 根据电源、SOC、USB 和风机状态选择显示模式；
//               支持关闭、功能显示和 SOC 闪烁三种模式；
//               USB 功能显示通过标志可保持约 5s；
//               SOC 未达到 100% 时执行周期闪烁；
//               根据电源状态及高亮请求调整显示亮度；
//               非 SOC 闪烁状态下会持续重置 _timer
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_logic(void)
{
    static timer_base_t _timer      = {0};
    static timer_base_t _timer_soc  = {0};
    static timer_base_t _timer_func = {0};

    display_state_t state;

    /*
     * 根据系统电源及运行状态确定显示内容。
     */
	if(factory_test.enter_flg)
	{
		state = APP_DISPLAY_FUNC;
	}
    else if (System.logic.power)
    {
        /* 低电量或负载限制优先显示 SOC。 */
        if (power_off_low_battery_detection())
        { 
            state = APP_DISPLAY_SOC_BLINK_QUICK;
        }
        /*
         * USB 已插入且 VIN 控制状态为 false 时，
         * 根据风机运行状态和显示通过标志选择显示内容。
         */
        else if (System.logic.usb_present && System.io_real.bit.vin_ctrl == false)
        {
            /* 风机关闭时显示闪烁 SOC。 */
            if (System.logic.fan_mode == FAN_MODE_0)
            {
                state = APP_DISPLAY_SOC_BLINK_SLOW;
            }
            else
            {
                /*
                 * USB 功能显示通过标志有效时，
                 * 暂时显示风机档位。
                 */
                if (System.logic.display_usb_pass_state)
                {
                    /* 状态 1 转换为状态 2，并启动保持计时。 */
                    if (System.logic.display_usb_pass_state == 1)
                    {
                        System.logic.display_usb_pass_state = 2;
                        timer_base_Rst(&_timer_func);
                    }

                    state = APP_DISPLAY_FUNC;
                }
                else
                {
                    state = APP_DISPLAY_SOC_BLINK_SLOW;
                }
            }
        }
        else
        {
            /* 正常开机状态显示风机档位及功能图标。 */
            state = APP_DISPLAY_FUNC;
        }
    }
    else
    {
        /* 关机充电状态显示闪烁 SOC。 */
        if (power_off_charging_detection())
        {
            state = APP_DISPLAY_SOC_BLINK_SLOW;
        }
        else
        {
            /* 其他关机状态关闭显示内容。 */
            state = APP_DISPLAY_CLOSE;
        }
    }

    /*
     * 保留原有计时器处理逻辑：
     * 非 SOC 闪烁状态下重置亮度计时器。
     */
    if (!(state == APP_DISPLAY_SOC_BLINK_SLOW || state == APP_DISPLAY_SOC_BLINK_QUICK) 
	|| bms_battery.soc_Init == false)
    {
        timer_base_Rst(&_timer_soc);
    }

    /*
     * 根据显示状态更新数字及图标缓存。
     */
    switch (state)
    {
        case APP_DISPLAY_CLOSE:
        {
            /* 关闭全部数字及功能图标。 */
            app_display_close();
            break;
        }

        case APP_DISPLAY_FUNC:
        {
            /* 显示风机档位及功能图标。 */
            app_display_func();
			app_display_factory_test();
            break;
        }

        case APP_DISPLAY_SOC_BLINK_SLOW:
        case APP_DISPLAY_SOC_BLINK_QUICK:
        {
            /* 更新当前 SOC 显示。 */
            app_display_soc();

            /* SOC 未达到 100% 时执行闪烁。 */
            if (bms_battery.soc_info.soc + 0.5 < 100.0)
            {
                uint16_t Blink_interval = (state == APP_DISPLAY_SOC_BLINK_SLOW) ? 1010 : 510;
                /* 超过 500ms 后关闭数字显示。 */
                if (timer_base_Count(&_timer_soc) > Blink_interval)
                {
                    app_display_close();

                    /* 超过 1000ms 后重新开始闪烁周期。 */
                    if (timer_base_Count(&_timer_soc) > Blink_interval * 2)
                    {
                        timer_base_Rst(&_timer_soc);
                    }
                }
            }
            else
            {
                /* 电量已满时重置闪烁计时器。 */
                timer_base_Rst(&_timer_soc);
            }

            break;
        }

        default:
        {
            /* 无效显示状态下关闭数字及图标。 */
            app_display_close();
            break;
        }
    }

    /*
     * USB 功能显示保持状态管理。
     *
     * 状态 2：正在执行 5s 功能显示保持。
     * 超时后清除通过标志。
     */
    if (System.logic.display_usb_pass_state == 2)
    {
        if (timer_base_Count(&_timer_func) > 5000U)
        {
            System.logic.display_usb_pass_state = 0;
        }
    }
    else
    {
        /* 非保持状态下清除标志并复位计时器。 */
        System.logic.display_usb_pass_state = 0;
        timer_base_Rst(&_timer_func);
    }

    /*
     * 根据系统电源状态及高亮请求管理显示亮度。
     */
    if (System.logic.power == false)
    {
        /* 设备关机时采用最低亮度。 */
        aip650e.ctrl.bit.brightness = BRIGHTNESS_1_LEVEL;
    }
    else if (System.logic.highlight_flg)
    {
        /* 操作触发或 SOC 未初始化时提高亮度。 */
        timer_base_Rst(&_timer);

        System.logic.highlight_flg  = false;
        aip650e.ctrl.bit.brightness = BRIGHTNESS_7_LEVEL;
    }
    else if (timer_base_Count(&_timer) > 10000U)
    {
        /* 超过 10s 后降低显示亮度。 */
        aip650e.ctrl.bit.brightness = BRIGHTNESS_1_LEVEL;
    }
}


/* Fault display -----------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : app_display_faultCode
//  Description: 获取当前系统保护及故障状态位掩码
//  Param      : None
//  Return     : 当前有效故障位掩码，Bit0～Bit6
//  Others     : Bit0：电池欠压；
//               Bit1：电池过压；
//               Bit2：USB 过压；
//               Bit3：USB 欠压；
//               Bit4：温度过高；
//               Bit5：电流过高；
//               Bit6：风机运行故障；
//               支持多个故障同时有效，不修改原始故障状态
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static uint8_t app_display_faultCode(void)
{
    uint8_t fault = 0U;

    if (System.fault_hold.bit.batteryHigh)
    {
        fault |= (1U << 0);
    }

    if (System.fault_hold.bit.usbHigh)
    {
        fault |= (1U << 1);
    }

    if (System.fault_hold.bit.usbLow)
    {
        fault |= (1U << 2);
    }

    if (System.fault_hold.bit.tempHigh)
    {
        fault |= (1U << 3);
    }

    if (System.fault_hold.bit.currentHigh)
    {
        fault |= (1U << 4);
    }

    if (System.err.bit.fan_err)
    {
        fault |= (1U << 5);
    }

    if (System.fault_hold.bit.batteryLow)
    {
        fault |= (1U << 6);
    }

    return fault;
}


/*******************************************************************************
//  Function   : app_display_fault
//  Description: 根据故障发生顺序执行故障代码闪烁显示
//  Param      : None
//  Return     : None
//  Others     : 使用 FIFO 队列记录有效故障的发生顺序；
//               新增故障加入队尾；
//               已消除故障从队列中移除；
//               优先显示最早发生且仍然有效的故障；
//               显示故障变化时重新启动闪烁计时；
//               每 APP_DISPLAY_FAULT_BLINK_MS 切换显示状态；
//               系统关机或 SOC 未初始化时清除故障显示队列；
//               不修改系统保护故障锁存状态
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_fault(void)
{
    static timer_base_t _timer = {0};

    /* 当前有效故障队列。 */
    static uint8_t fault_queue[APP_DISPLAY_FAULT_NUM] = {0};

    /* 有效故障数量。 */
    static uint8_t fault_count = 0U;

    /* 上一次故障位掩码。 */
    static uint8_t last_fault = 0U;

    /* 当前显示的故障编号。 */
    static uint8_t display_FaultCode = 0U;

    /* 故障显示与空白交替标志。 */
    static bool blink_flg = false;

    uint8_t curr_fault;
    uint8_t new_fault;
    uint8_t curr_FaultCode;
    uint8_t i;
    uint8_t j;

    /*
     * 系统关机或 SOC 尚未初始化时，
     * 清除故障队列及显示计时。
     */
    if (System.logic.power == false || bms_battery.soc_Init == false)
    {
        fault_count       = 0U;
        last_fault        = 0U;
        display_FaultCode = 0U;
        blink_flg         = false;

        timer_base_Rst(&_timer);
        return;
    }

    /* 获取当前有效故障状态。 */
	curr_fault = factory_test.enter_flg ? app_factory_test_faultCode() : app_display_faultCode();

    /* 获取本轮新增故障位。 */
    new_fault = curr_fault & (uint8_t)(~last_fault);

    /*
     * 移除队列中已消除的故障。
     * 使用双下标压缩，保留其他故障的原有顺序。
     */
    j = 0U;

    for (i = 0U; i < fault_count; i++)
    {
        if (curr_fault & (1U << (fault_queue[i] - 1U)))
        {
            fault_queue[j++] = fault_queue[i];
        }
    }

    /* 更新有效故障数量。 */
    fault_count = j;

    /*
     * 将新故障加入队尾。
     * 同轮出现多个故障时按照故障位编号顺序入队。
     */
    for (i = 0U; i < APP_DISPLAY_FAULT_NUM; i++)
    {
        if (new_fault & (1U << i))
        {
            if (fault_count < APP_DISPLAY_FAULT_NUM)
            {
                fault_queue[fault_count++] = i + 1U;
            }
        }
    }

    /* 记录本轮故障掩码。 */
    last_fault = curr_fault;

    /* 获取队列中的第一个有效故障。 */
    curr_FaultCode = (fault_count > 0U) ? fault_queue[0] : 0U;

    /* 故障代码发生变化时重新开始闪烁。 */
    if (display_FaultCode != curr_FaultCode)
    {
        display_FaultCode = curr_FaultCode;
        blink_flg         = true;

        timer_base_Rst(&_timer);
    }

    /* 没有有效故障时结束显示。 */
    if (display_FaultCode == 0U)
    {
        return;
    }

    /* 到达闪烁间隔后切换显示状态。 */
    if (timer_base_Count(&_timer) >= APP_DISPLAY_FAULT_BLINK_MS)
    {
        blink_flg = !blink_flg;
        timer_base_Rst(&_timer);
    }

    /* 清空数字缓存，准备显示故障代码。 */
    display.bit.showNum[0] = 0U;
    display.bit.showNum[1] = APP_DISPLAY_NUM_BLANK;
    display.bit.showNum[2] = APP_DISPLAY_NUM_BLANK;

    /* 关闭百分比图标。 */
    display.bit.percentageIcon = false;

    /* 请求下一轮显示提高亮度。 */
    System.logic.highlight_flg = true;

    /* 亮显阶段显示故障字符和数字。 */
    if (blink_flg)
    {
        display.bit.showNum[1] = APP_DISPLAY_FAULT_CHAR;
        display.bit.showNum[2] = display_FaultCode;
    }
}


/*******************************************************************************
//  Function   : app_display_longPass_soc
//  Description: 处理风机及雾化按键长按触发的 SOC 显示
//  Param      : None
//  Return     : None
//  Others     : 仅在系统开机且 SOC 已初始化时执行；
//               检测风机或雾化按键长按保持事件；
//               满足条件时直接调用 app_display_soc()；
//               请求下一轮提高显示亮度；
//               不处理主动 SOC 显示请求和 5s 保持计时
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_longPass_soc(void)
{
    /* 关机或 SOC 未初始化时不执行长按电量显示。 */
    if (System.logic.power == false || bms_battery.soc_Init == false)
    {
        return;
    }

    /*
     * 检测风机或雾化按键长按保持事件。
     */
    if ((botton_getEvent(BUTTON_ITEM_FAN)  == BUTTON_EVENT_LONG_PRESS_HOLD) ||
        (botton_getEvent(BUTTON_ITEM_MIST) == BUTTON_EVENT_LONG_PRESS_HOLD))
    {
        /* 显示当前电池 SOC。 */
        app_display_soc();

        /* 请求提高显示亮度。 */
        System.logic.highlight_flg = true;
    }
}

#endif /* APP_PROJECT */


/* Bootloader display logic ------------------------------------------------------------------------------------------*/

#ifdef BOOT_PROJECT

/*******************************************************************************
//  Function   : boot_display_logic
//  Description: 根据 OTA 状态更新 Bootloader 显示内容
//  Param      : None
//  Return     : None
//  Others     : START 状态固定显示 UP；
//               PROGRAMMING 状态每 500ms 切换空白与 UP；
//               其他状态保留已有显示缓存；
//               关闭 APP 专用功能图标；
//               显示亮度固定为 3 级
//  Author     : Chen Liang 2026-11-02
*******************************************************************************/
static void boot_display_logic(void)
{
    static timer_base_t _timer = {0};

    /* 关闭 APP 功能图标。 */
    display.bit.percentageIcon = false;
    display.bit.fanIcon        = false;
    display.bit.mist           = false;
    display.bit.cooling        = 0U;

    /* 根据 OTA 状态选择显示内容。 */
    switch (param_ota_state())
    {
        case OTC_STATUS_START:
        {
            /* OTA 开始：固定显示 UP。 */
            display.bit.showNum[0] = 0U;
            display.bit.showNum[1] = 11U;
            display.bit.showNum[2] = 12U;
            break;
        }

        case OTC_STATUS_PROGRAMMING:
        {
            /* 前 500ms 显示空白。 */
            if (timer_base_Count(&_timer) <
                APP_DISPLAY_BOOT_SWITCH_MS)
            {
                app_display_showNum(0U, false);
                display.bit.percentageIcon = false;
            }
            /* 后 500ms 显示 UP。 */
            else if (timer_base_Count(&_timer) <
                     (APP_DISPLAY_BOOT_SWITCH_MS * 2U))
            {
                display.bit.showNum[0] = 0U;
                display.bit.showNum[1] = 11U;
                display.bit.showNum[2] = 12U;
            }
            else
            {
                /* 结束当前闪烁周期。 */
                timer_base_Rst(&_timer);
            }

            break;
        }

        default:
        {
            /* 其他 OTA 状态保留显示缓存。 */
            break;
        }
    }

    /* 设置 Bootloader 显示亮度。 */
    aip650e.ctrl.bit.brightness = BRIGHTNESS_3_LEVEL;
}

#endif /* BOOT_PROJECT */


/* Display test ------------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : test_display_logic
//  Description: 测试数码管数字及功能图标
//  Param      : None
//  Return     : None
//  Others     : 当前通过条件编译禁用；
//               按 200ms 周期执行显示测试；
//               测试数字及风机、雾化、百分比、制冷图标；
//               函数末尾的固定显示会覆盖动态测试内容
//  Author     : Chen Liang 2026-11-02
*******************************************************************************/
#if 0
static void test_display_logic(void)
{
    static timer_base_t _timer = {0};
    static int Cnt = 0;

    if (System.logic.power == 0)
    {
        display.bit.percentageIcon = false;
        display.bit.fanIcon        = false;
        display.bit.mist           = false;
        display.bit.cooling        = false;

        app_display_showNum(0U, false);

        timer_base_Rst(&_timer);
        Cnt = 0;
    }
    else
    {
        if (timer_base_Timing(&_timer, 200))
        {
            Cnt++;

            /* 清除上一次测试状态。 */
            display.bit.percentageIcon = false;
            display.bit.fanIcon        = false;
            display.bit.mist           = false;
            display.bit.cooling        = false;

            app_display_showNum(0U, false);

            switch (Cnt)
            {
                case 0:
                case 1:
                case 2:
                    break;

                case 3:
                case 4:
                case 5:
                case 6:
                case 7:
                case 8:
                case 9:
                case 10:
                case 11:
                case 12:
                    app_display_showNum((Cnt - 3) * 11, true);
                    break;

                case 13:
                    app_display_showNum(100, true);
                    break;

                case 14:
                    display.bit.fanIcon = true;
                    break;

                case 15:
                    display.bit.mist = true;
                    break;

                case 16:
                    display.bit.percentageIcon = true;
                    break;

                case 17:
                    display.bit.cooling = 1;
                    break;

                case 18:
                    display.bit.cooling = 2;
                    break;

                case 19:
                    display.bit.cooling = 4;
                    break;

                default:
                    Cnt = 0;
                    break;
            }
        }
    }

    /* 固定测试所有数字及图标。 */
    app_display_showNum(188, true);

    display.bit.cooling        = 7;
    display.bit.percentageIcon = true;
    display.bit.mist           = true;
    display.bit.fanIcon        = true;
}
#endif


/* Exported functions ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : app_display_Init
//  Description: 初始化 AiP650E 应用层显示模块
//  Param      : None
//  Return     : None
//  Others     : 初始化 AiP650E 底层驱动；
//               写入默认显示控制参数；
//               不直接执行应用层显示逻辑
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
void app_display_Init(void)
{
    /* 初始化 AiP650E 驱动。 */
    aip650_init();

    /* 设置默认显示控制参数。 */
    (void)aip650_WriteControl(&aip650e.ctrl);
}


/*******************************************************************************
//  Function   : app_display_task
//  Description: 执行 AiP650E 周期显示任务
//  Param      : None
//  Return     : None
//  Others     : APP 工程依次执行正常状态、故障和长按 SOC 显示；
//               BOOT 工程更新 OTA 升级状态；
//               将应用层显示缓存转换为硬件段码；
//               最后同步控制寄存器及显示 RAM
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
void app_display_task(void)
{
#ifdef APP_PROJECT
    /* 更新正常运行状态、功能显示及亮度。 */
    app_display_logic();

    /* 根据故障队列更新故障代码。 */
    app_display_fault();

    /* 根据按键长按事件更新 SOC 显示。 */
    app_display_longPass_soc();
#endif

#ifdef BOOT_PROJECT
    /* 更新 OTA 状态显示。 */
    boot_display_logic();
#endif

    /* 将数字及功能图标转换为硬件段码。 */
    app_display_convert();

    /* 将显示缓存同步至 AiP650E。 */
    app_display_dev();
}
