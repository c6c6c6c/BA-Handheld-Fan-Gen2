
/**
 ***********************************************************************************************************************
 * @file    app_display.c
 * @brief   AiP650E 显示管理，实现风机档位、SOC 电量、故障代码、OTA 状态及亮度控制
 * @author  Leo Chen
 * @version 1.0.0
 * @date    2026-10-21
 ***********************************************************************************************************************
 * @note
 *         1. APP_PROJECT 支持风机档位、电池 SOC、功能图标及故障代码显示。
 *         2. BOOT_PROJECT 支持 Bootloader OTA 升级状态显示。
 *         3. 使用 DIG1、DIG2 段码表转换数字与字符。
 *         4. 通过 DIG3 控制风机、雾化、百分比及制冷功能图标。
 *         5. 根据运行状态、按键事件及 SOC 初始化状态更新显示。
 *         6. 支持休眠唤醒后的快速显示刷新。
 *         7. 使用故障队列记录当前有效故障的发生顺序。
 *         8. 周期性强制刷新显示控制寄存器及 COM 显示 RAM。
 ***********************************************************************************************************************
 * @copyright Copyright (c) 1999-2025 ShenZhen H&T Control Technology Co., Ltd. All rights reserved.
 ***********************************************************************************************************************
 */

/* Includes ----------------------------------------------------------------------------------------------------------*/

#include "app_display.h"
#include "timer_base.h"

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

/** 快速刷新时间参数，单位 ms；当前代码尚未直接使用 */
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
            .segment        = AIP650_7_SEGMENT,    /**< 七段显示模式 */
            .brightness     = BRIGHTNESS_4_LEVEL,  /**< 默认亮度等级 */
            .sleeping       = false,               /**< 禁止芯片睡眠 */
            .displayEnabled = true                 /**< 使能显示输出 */
        }
    },

    .show = {0xFFU, 0xFFU, 0xFFU, 0xFFU}           /**< COM1～COM4 显示缓存 */
};

/** 应用层显示状态，保存数字索引及功能图标状态 */
app_display_t display;


/* Private constants ------------------------------------------------------------------------------------------------*/

/**
 * @brief DIG1 数字及字符段码表
 * @note  索引 0～9  对应数字 0～9；
 *        索引 10～16 对应字符 F、U、P、d、n、E、r。
 *
 *        SEG1_A～SEG1_G 对应 DIG1 的实际硬件段线。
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
 * @note  索引定义与 DIG1 段码表一致，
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
//               正常情况下每 1000ms 强制刷新所有 COM 显示 RAM；
//               APP_PROJECT 中 sleep_fast_display 非零时立即强制刷新；
//               每次快速刷新完成后将 sleep_fast_display 递减一次；
//               强制刷新后重新开始正常刷新周期
//  Author     : Chen Liang 2026-10-22
*******************************************************************************/
static void app_display_dev(void)
{
    static timer_base_t _time = {0};
    uint8_t i;

    /* 将显示段码缓存中的变化同步至 AiP650E。 */
    (void)aip650_write_segments(aip650e.show);

    /* 控制参数发生变化时重新写入控制寄存器。 */
    if (aip650_ctrl_data() != aip650e.ctrl.data)
    {
        (void)aip650_WriteControl(&aip650e.ctrl);
    }

    /*
     * 判断是否需要强制刷新显示 RAM。
     *
     * 正常状态：每 1000ms 执行一次。
     * APP 唤醒：sleep_fast_display 非零时立即执行。
     */
#ifdef APP_PROJECT
    if (timer_base_Count(&_time) >= APP_DISPLAY_REFRESH_TIME_MS || System.logic.sleep_fast_display)
#else
    if (timer_base_Count(&_time) >= APP_DISPLAY_REFRESH_TIME_MS)
#endif
    {
#ifdef APP_PROJECT
        /*
         * 快速刷新请求有效时，将剩余刷新次数递减。
         * 当前次数与 app_display_task() 的调用频率相关。
         */
        if (System.logic.sleep_fast_display){System.logic.sleep_fast_display--;}
#endif

        /* 强制更新显示控制寄存器。 */
        (void)aip650_WriteControl(&aip650e.ctrl);

        /* 依次强制写入所有 COM 显示段码。 */
        for (i = 0U; i < AIP650E_COM_COUNT; i++)
        {
            (void)aip650_write_digit(i, aip650e.show[i]);
        }

        /* 重新开始正常强制刷新计时。 */
        timer_base_Rst(&_time);
    }
}


/*******************************************************************************
//  Function   : app_display_convert
//  Description: 将应用层数字、字符及功能图标转换为硬件段码
//  Param      : None
//  Return     : None
//  Others     : DIG1 和 DIG2 根据数字索引查找段码表；
//               非法索引对应空白显示；
//               DIG4 用于显示独立百位数字 1；
//               DIG3 用于控制雾化、风机、百分比及制冷图标
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
static void app_display_convert(void)
{
    /* 转换 DIG1 段码，非法索引关闭数码管。 */
    aip650e.show[0] =
        display.bit.showNum[1] >= sizeof(aip650e_seglist1)
        ? 0U : aip650e_seglist1[display.bit.showNum[1]];

    /* 转换 DIG2 段码，非法索引关闭数码管。 */
    aip650e.show[1] =
        display.bit.showNum[2] >= sizeof(aip650e_seglist2)
        ? 0U : aip650e_seglist2[display.bit.showNum[2]];

    /* 根据百位标志控制独立数字 1 的笔段。 */
    aip650e.show[3] = display.bit.showNum[0] == 1U ? 0x03U : 0U;

    /* 清除 DIG3 的图标段码缓存。 */
    aip650e.show[2] = 0U;

    /* Bit0：雾化功能图标。 */
    aip650e.show[2] |= ((display.bit.mist != 0U)) << 0;

    /* Bit1：风机功能图标。 */
    aip650e.show[2] |= ((display.bit.fanIcon != 0U)) << 1;

    /* Bit2：电量百分比图标。 */
    aip650e.show[2] |= ((display.bit.percentageIcon != 0U)) << 2;

    /* Bit3～Bit5：制冷功能图标。 */
    aip650e.show[2] |= (display.bit.cooling & 0x07U) << 3;
}


/*******************************************************************************
//  Function   : app_display_showNum
//  Description: 更新应用层数码管数字显示缓存
//  Param      : num       - 待显示的数字，范围 0～199
//               IsDisplay - 是否使能数字显示
//  Return     : None
//  Others     : 支持 0～199 的数字显示；
//               100～199 使用独立百位数字 1；
//               小于 10 时隐藏十位；
//               关闭显示或数值超过 199 时清空数字缓存
//  Author     : Chen Liang 2026-10-23
*******************************************************************************/
static void app_display_showNum(uint8_t num, bool IsDisplay)
{
    if (IsDisplay && (num <= 199U))
    {
        /* 数值不小于 100 时启用独立百位。 */
        display.bit.showNum[0] = (num >= 100U);

        /* 数值不小于 10 时显示十位，否则关闭十位。 */
        display.bit.showNum[1] = num >= 10U ? (num / 10U) % 10U : APP_DISPLAY_NUM_BLANK;

        /* 原调试代码：显示包括前导零在内的十位。 */
        //display.bit.showNum[1] = (num / 10U) % 10U;

        /* 更新个位数字。 */
        display.bit.showNum[2] = num % 10U;
    }
    else
    {
        /* 关闭百位、十位和个位显示。 */
        display.bit.showNum[0] = 0U;
        display.bit.showNum[1] = APP_DISPLAY_NUM_BLANK;
        display.bit.showNum[2] = APP_DISPLAY_NUM_BLANK;
    }
}


#ifdef APP_PROJECT

/* Application display logic -----------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : app_display_fanmode
//  Description: 更新风机档位显示内容
//  Param      : fanmode - 待显示的风机档位
//  Return     : None
//  Others     : 关闭独立百位数字；
//               DIG1 显示字符 F；
//               DIG2 显示档位对 10 取模后的数字
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_fanmode(uint8_t fanmode)
{
    /* 关闭百位数字。 */
    display.bit.showNum[0] = 0U;

    /* DIG1 显示字符 F。 */
    display.bit.showNum[1] = 10U;

    /* DIG2 显示当前风机档位。 */
    display.bit.showNum[2] = fanmode % 10U;
}


/*******************************************************************************
//  Function   : power_off_charging_detection
//  Description: 检测设备关机状态下的充电显示条件
//  Param      : None
//  Return     : true=满足显示条件，false=不满足条件
//  Others     : 设备处于关机状态；
//               USB 输入已连接；
//               电池状态为充电中或已充满；
//               本函数仅判断显示条件，不修改电池状态
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static bool power_off_charging_detection()
{
    if (!System.logic.power
    &&  System.logic.usb_present
    && ((bms_battery.state == BAT_STATE_FULL) || (bms_battery.state == BAT_STATE_CHARGING)))
    {
        return true;
    }

    return false;
}


/*******************************************************************************
//  Function   : power_off_low_battery_detection
//  Description: 检测开机状态下的低电量或负载限制提示条件
//  Param      : None
//  Return     : true=满足提示条件，false=不满足条件
//  Others     : 系统处于开机状态；
//               SOC 低于 0.5% 或负载限制更新标志有效；
//               仅用于判断是否进入 SOC 提示显示；
//               不直接执行低电量保护或关机
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static bool power_off_low_battery_detection()
{
    if (System.logic.power == 1 && (bms_battery.soc_info.soc < 0.5 || System.logic.limit_update))
    {
        return true;
    }

    return false;
}


/*******************************************************************************
//  Function   : app_display_logic
//  Description: 根据设备状态更新正常显示、唤醒提示及亮度
//  Param      : None
//  Return     : None
//  Others     : SOC 未初始化且唤醒来源为风扇或雾化按键时，
//               在无低电量及负载限制条件下显示相应功能提示；
//               正常开机时显示风机档位及功能图标；
//               关机时默认清除数字和功能图标；
//               有显示操作或 SOC 尚未初始化时提高亮度；
//               无操作超过 10s 后降低亮度；
//               SOC 未初始化时重置 SOC 闪烁计时并退出；
//               关机充电或开机低电量时闪烁显示 SOC
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_logic(void)
{
    static timer_base_t _timer     = {0};
    static timer_base_t _timer_soc = {0};

    /*
     * SOC 初始化尚未完成时，
     * 根据休眠唤醒来源临时显示风扇或雾化按键提示。
     *
     * 要求当前没有低电量及负载限制提示条件。
     */
    if (bms_battery.soc_Init == false
    && !(bms_battery.soc_info.soc < 0.5 || System.logic.limit_update)
    && (sleep_ctrl.rouse.bit.fan_btn || sleep_ctrl.rouse.bit.mist_btn))
    {
        /* 风扇按键唤醒时显示第一档对应的数字。 */
        if (sleep_ctrl.rouse.bit.fan_btn)
        {
            app_display_fanmode(FAN_MODE_TYPE_NUM - FAN_MODE_1);
            display.bit.fanIcon = true;
        }
        else
        {
            /* 雾化按键唤醒时默认显示 F0。 */
            app_display_fanmode(FAN_MODE_0);
            display.bit.fanIcon = false;
        }

        /* 根据唤醒来源更新雾化图标。 */
        display.bit.mist = sleep_ctrl.rouse.bit.mist_btn;

        /* 功能按键提示期间关闭百分比图标。 */
        display.bit.percentageIcon = false;
    }
    else if (System.logic.power)
    {
        /* 更新风机、雾化及百分比图标状态。 */
        display.bit.percentageIcon = false;
        display.bit.fanIcon        = (System.logic.fan_mode  != 0U);
        display.bit.mist           = (System.logic.mist_duty != 0U) || System.logic.mist_mode == MIST_MODE_CONTINUE;

        /* 根据实际风机模式转换显示档位。 */
        if (System.logic.fan_mode > FAN_MODE_0 && System.logic.fan_mode < FAN_MODE_TYPE_NUM)
        {
            app_display_fanmode(FAN_MODE_TYPE_NUM - System.logic.fan_mode);
        }
        else
        {
            /* 风机关闭或模式无效时显示 F0。 */
            app_display_fanmode(FAN_MODE_0);
        }
    }
    else
    {
        /* 系统关机时关闭功能图标。 */
        display.bit.percentageIcon = false;
        display.bit.fanIcon        = false;
        display.bit.mist           = false;

        /* 默认关闭数字显示。 */
        app_display_showNum(0U, false);
    }

    /*
     * 检测是否需要提高显示亮度。
     *
     * 发生显示操作，或 SOC 初始化尚未完成时，
     * 使用最高亮度并重新开始无操作计时。
     */
    if (System.logic.display_flg || bms_battery.soc_Init == false)
    {
        timer_base_Rst(&_timer);

        System.logic.display_flg    = false;
        aip650e.ctrl.bit.brightness = BRIGHTNESS_7_LEVEL;
    }
    else if (timer_base_Count(&_timer) > 10000U)
    {
        /* 超过 10s 无操作后降低显示亮度。 */
        aip650e.ctrl.bit.brightness = BRIGHTNESS_1_LEVEL;
    }

    /*
     * SOC 尚未初始化时不执行电量提示，
     * 同时清除上一轮 SOC 闪烁计时。
     */
    if (bms_battery.soc_Init == false)
    {
        timer_base_Rst(&_timer_soc);
        return;
    }

    /*
     * 关机充电或开机低电量提示：
     * 1. 显示四舍五入后的 SOC 数值；
     * 2. 开启百分比图标；
     * 3. SOC 未达到 100% 时闪烁数字；
     * 4. 根据提示类型设置显示亮度。
     */
    if (power_off_charging_detection() || power_off_low_battery_detection())
    {
        /* 显示当前电池 SOC。 */
        app_display_showNum(bms_battery.soc_info.soc + 0.5, true);

        /* 开启电量百分比图标。 */
        display.bit.percentageIcon = true;

        /* SOC 未达到 100% 时执行闪烁显示。 */
        if (bms_battery.soc_info.soc + 0.5 < 100.0)
        {
            /* 前 500ms 关闭数字和百分比图标。 */
            if (timer_base_Count(&_timer_soc) < 500U)
            {
                app_display_showNum(0U, false);
                display.bit.percentageIcon = false;
            }
            /* 超过 1000ms 后重新开始闪烁周期。 */
            else if (timer_base_Count(&_timer_soc) > 1000U)
            {
                timer_base_Rst(&_timer_soc);
            }
        }

        /* 关机充电提示使用 2 级亮度。 */
        if (!power_off_low_battery_detection())
        {
            aip650e.ctrl.bit.brightness = BRIGHTNESS_2_LEVEL;
            System.logic.display_flg    = true;
        }
        else
        {
            /* 开机低电量提示使用 7 级亮度。 */
            aip650e.ctrl.bit.brightness = BRIGHTNESS_7_LEVEL;
        }
    }
}


/* Fault display -----------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : app_display_faultCode
//  Description: 获取当前系统保护及故障状态位掩码
//  Param      : None
//  Return     : 当前有效故障位掩码，Bit0～Bit6
//  Others     : 独立检查电池欠压、电池过压、USB 过压、USB 欠压、
//               温度过高、电流过高及风机运行异常；
//               支持多个故障同时有效；
//               不修改原始故障及保护锁存状态
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static uint8_t app_display_faultCode(void)
{
    uint8_t fault = 0U;

    if (System.fault_hold.bit.batteryLow)  {fault |= (1U << 0);} /* 电池欠压 */
    if (System.fault_hold.bit.batteryHigh) {fault |= (1U << 1);} /* 电池过压 */
    if (System.fault_hold.bit.usbHigh)     {fault |= (1U << 2);} /* USB 过压 */
    if (System.fault_hold.bit.usbLow)      {fault |= (1U << 3);} /* USB 欠压 */
    if (System.fault_hold.bit.tempHigh)    {fault |= (1U << 4);} /* 温度过高 */
    if (System.fault_hold.bit.currentHigh) {fault |= (1U << 5);} /* 电流过高 */
    if (System.err.bit.fan_err)            {fault |= (1U << 6);} /* 风机故障 */

    return fault;
}


/*******************************************************************************
//  Function   : app_display_fault
//  Description: 根据故障发生顺序显示故障代码
//  Param      : None
//  Return     : None
//  Others     : 使用故障队列记录当前有效故障的发生顺序；
//               新增故障加入队尾，已消除故障从队列中移除；
//               优先显示最早发生且尚未解除的故障；
//               故障切换时重新开始闪烁周期；
//               每 APP_DISPLAY_FAULT_BLINK_MS 切换亮显状态；
//               系统关机或 SOC 未初始化时复位显示队列；
//               不修改系统保护及故障锁存状态
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_fault(void)
{
    static timer_base_t _timer = {0};

    /* 有效故障队列，保存编号 1～APP_DISPLAY_FAULT_NUM。 */
    static uint8_t fault_queue[APP_DISPLAY_FAULT_NUM] = {0};

    /* 当前有效故障数量。 */
    static uint8_t fault_count = 0U;

    /* 上一次故障状态位掩码。 */
    static uint8_t last_fault = 0U;

    /* 当前正在显示的故障编号，0 表示无故障。 */
    static uint8_t display_FaultCode = 0U;

    /* 故障闪烁显示状态。 */
    static bool blink_flg = false;

    uint8_t curr_fault;
    uint8_t new_fault;
    uint8_t curr_FaultCode;
    uint8_t i;
    uint8_t j;

    /*
     * 系统关机或 SOC 尚未初始化时，
     * 清除故障显示队列及相关计时。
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

    /* 获取当前故障位掩码。 */
    curr_fault = app_display_faultCode();

    /* 获取本轮新增的故障位。 */
    new_fault = curr_fault & (uint8_t)(~last_fault);

    /*
     * 清除队列中已经解除的故障，
     * 保留其他有效故障的原有排列顺序。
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
     * 将本轮新增故障加入队列末尾。
     * 同时新增多个故障时按照故障位编号顺序入队。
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

    /* 保存当前故障状态，用于下次计算新增故障。 */
    last_fault = curr_fault;

    /* 读取当前最优先显示的故障编号。 */
    curr_FaultCode = (fault_count > 0U) ? fault_queue[0] : 0U;

    /* 显示故障切换时重新启动闪烁计时。 */
    if (display_FaultCode != curr_FaultCode)
    {
        display_FaultCode = curr_FaultCode;
        blink_flg         = true;

        timer_base_Rst(&_timer);
    }

    /* 没有有效故障时退出。 */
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

    /* 故障显示覆盖普通数字显示。 */
    display.bit.showNum[0] = 0U;
    display.bit.showNum[1] = APP_DISPLAY_NUM_BLANK;
    display.bit.showNum[2] = APP_DISPLAY_NUM_BLANK;

    /* 关闭百分比图标。 */
    display.bit.percentageIcon = false;

    /* 请求刷新显示状态。 */
    System.logic.display_flg = true;

    /* 亮显阶段显示当前故障代码。 */
    if (blink_flg)
    {
        display.bit.showNum[1] = APP_DISPLAY_FAULT_CHAR;
        display.bit.showNum[2] = display_FaultCode - 1U;
    }
}


/*******************************************************************************
//  Function   : app_display_soc
//  Description: 根据按键事件及应用层请求切换 SOC 显示
//  Param      : None
//  Return     : None
//  Others     : 仅在设备开机且 SOC 已初始化时执行；
//               display_soc_flg 有效时累计 5s 显示时间；
//               超时或检测到有效故障时清除主动 SOC 显示请求；
//               风机、雾化按键长按保持期间仍可触发 SOC 显示；
//               显示 SOC 时关闭其他功能图标并请求刷新
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_soc(void)
{
    static timer_base_t _timer = {0};

    /*
     * 设备关机或 SOC 尚未初始化时，
     * 不处理 SOC 显示并重新开始显示计时。
     */
    if (System.logic.power == false || bms_battery.soc_Init == false)
    {
        timer_base_Rst(&_timer);
        return;
    }

    /*
     * 主动 SOC 显示请求有效时，
     * 超过 5s 或出现故障后取消本次主动显示。
     */
    if (System.logic.display_soc_flg)
    {
        if (timer_base_Count(&_timer) > 5000 || app_display_faultCode())
        {
            System.logic.display_soc_flg = false;
            timer_base_Rst(&_timer);
        }
    }

    /*
     * SOC 显示触发条件：
     * 1. 风机按键长按保持；
     * 2. 雾化按键长按保持；
     * 3. 应用层主动请求显示 SOC。
     */ 
    if ((botton_getEvent(BUTTON_ITEM_FAN)  == BUTTON_EVENT_LONG_PRESS_HOLD) ||
        (botton_getEvent(BUTTON_ITEM_MIST) == BUTTON_EVENT_LONG_PRESS_HOLD) ||
        (System.logic.display_soc_flg == true))
    {
        /* 更新四舍五入后的 SOC 数值。 */
        app_display_showNum(bms_battery.soc_info.soc + 0.5, true);

        /* 请求刷新显示状态。 */
        System.logic.display_flg = true;

        /* 仅启用百分比图标。 */
        display.bit.percentageIcon = true;
        display.bit.fanIcon        = false;
        display.bit.mist           = false;
        display.bit.cooling        = 0;
    }
}

#endif /* APP_PROJECT */


/* Bootloader display logic ------------------------------------------------------------------------------------------*/

#ifdef BOOT_PROJECT

/*******************************************************************************
//  Function   : boot_display_logic
//  Description: 根据 OTA 升级状态更新 Bootloader 显示内容
//  Param      : None
//  Return     : None
//  Others     : START 状态固定显示 UP；
//               PROGRAMMING 状态按 500ms 间隔交替显示空白及 UP；
//               其他状态保留已有数字显示内容；
//               关闭应用层功能图标；
//               显示亮度固定为 3 级
//  Author     : Chen Liang 2026-11-02
*******************************************************************************/
static void boot_display_logic(void)
{
    static timer_base_t _timer = {0};

    /* 关闭 Application 专用功能图标。 */
    display.bit.percentageIcon = false;
    display.bit.fanIcon        = false;
    display.bit.mist           = false;
    display.bit.cooling        = 0U;

    /* 根据 OTA 状态切换显示内容。 */
    switch (param_ota_state())
    {
        case OTC_STATUS_START:
        {
            /* OTA 开始状态：显示 UP。 */
            display.bit.showNum[0] = 0U;
            display.bit.showNum[1] = 11U;
            display.bit.showNum[2] = 12U;

            break;
        }

        case OTC_STATUS_PROGRAMMING:
        {
            /* 前 500ms 关闭数字显示。 */
            if (timer_base_Count(&_timer) < APP_DISPLAY_BOOT_SWITCH_MS)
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
                /* 当前显示周期结束后重新计时。 */
                timer_base_Rst(&_timer);
            }

            break;
        }

        default:
        {
            /* 其他 OTA 状态保留当前数字显示缓存。 */
            break;
        }
    }

    /* Bootloader 使用 3 级显示亮度。 */
    aip650e.ctrl.bit.brightness = BRIGHTNESS_3_LEVEL;
}

#endif /* BOOT_PROJECT */


/* Display test ------------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : test_display_logic
//  Description: 测试数码管数字及功能图标显示
//  Param      : None
//  Return     : None
//  Others     : 当前通过条件编译禁用；
//               使用 200ms 周期切换测试状态；
//               依次测试数字及风扇、雾化、百分比、制冷图标；
//               函数末尾固定显示 188 和全部功能图标，
//               会覆盖前面的动态测试显示内容
//  Author     : Chen Liang 2026-11-02
*******************************************************************************/
#if 0
static void test_display_logic(void)
{
    static timer_base_t _timer = {0};
    static int Cnt = 0;

    if (System.logic.power == 0)
    {
        /* 设备关闭时清空显示并复位测试状态。 */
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
        /* 每 200ms 切换一次测试状态。 */
        if (timer_base_Timing(&_timer, 200))
        {
            Cnt++;

            /* 清除上一次测试的功能图标及数字。 */
            display.bit.percentageIcon = false;
            display.bit.fanIcon        = false;
            display.bit.mist           = false;
            display.bit.cooling        = false;

            app_display_showNum(0U, false);

            /* 根据计数值切换测试内容。 */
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

    /* 固定测试全部数字及图标，覆盖动态测试显示。 */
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
//  Others     : 初始化 AiP650E 底层通信及显示驱动；
//               写入应用层预置显示控制参数
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
void app_display_Init(void)
{
    /* 初始化 AiP650E 底层驱动。 */
    aip650_init();

    /* 写入默认显示控制参数。 */
    (void)aip650_WriteControl(&aip650e.ctrl);
}


/*******************************************************************************
//  Function   : app_display_task
//  Description: 执行应用层显示周期任务
//  Param      : None
//  Return     : None
//  Others     : APP_PROJECT 更新正常显示、故障显示及 SOC 显示；
//               BOOT_PROJECT 更新 OTA 升级显示；
//               将应用层数字与功能图标转换为硬件段码；
//               同步 AiP650E 显示 RAM 及控制寄存器
//  Author     : Chen Liang 2026-11-02
*******************************************************************************/
void app_display_task(void)
{
#ifdef APP_PROJECT
    /* 更新正常运行状态、风机档位、唤醒提示及亮度。 */
    app_display_logic();

    /* 根据按键长按及主动显示请求更新 SOC 显示。 */
    app_display_soc();

    /* 根据当前故障队列更新故障代码显示。 */
    app_display_fault();
#endif

#ifdef BOOT_PROJECT
    /* 更新 Bootloader OTA 升级显示。 */
    boot_display_logic();
#endif

    /* 将数字、字符及功能图标转换为硬件段码。 */
    app_display_convert();

    /* 同步显示数据与控制寄存器。 */
    app_display_dev();
}
