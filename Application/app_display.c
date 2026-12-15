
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
 *         4. 通过 DIG3 控制风扇、雾化、百分比及制冷功能图标。
 *         5. 根据系统运行状态及操作事件调整显示内容和亮度。
 *         6. 通过故障队列记录当前有效故障的发生顺序。
 *         7. 定时强制刷新显示控制寄存器及 COM 显示 RAM。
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

/** 显示寄存器强制刷新周期，单位 ms */
#define APP_DISPLAY_REFRESH_TIME_MS         1000U

/** 显示寄存器强制刷新周期，单位 ms */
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
 * @brief DIG1 数字与字符段码表
 * @note  索引 0～9  对应数字 0～9；
 *        索引 10～16 对应字符 F、U、P、d、n、E、r。
 *
 *        各段码通过 SEG1_A～SEG1_G 宏组合，
 *        与 DIG1 实际硬件段线映射保持一致。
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
 * @brief DIG2 数字与字符段码表
 * @note  索引定义与 DIG1 段码表一致，
 *        但使用 DIG2 对应的硬件段线映射。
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
//  Description: 同步显示缓存与 AiP650E 硬件控制状态
//  Param      : None
//  Return     : None
//  Others     : 写入发生变化的显示段码；
//               检测并更新显示控制寄存器；
//               每隔 APP_DISPLAY_REFRESH_TIME_MS 强制写入全部显示数据；
//               强制刷新用于降低通信异常造成的显示状态不一致
//  Author     : Chen Liang 2026-10-22
*******************************************************************************/
static void app_display_dev(void)
{
    static timer_base_t _time = {0};
    uint8_t i;

    /* 更新发生变化的 COM 显示数据。 */
    (void)aip650_write_segments(aip650e.show);

    /* 当显示控制参数变化时重新写入控制寄存器。 */
    if (aip650_ctrl_data() != aip650e.ctrl.data)
    {
        (void)aip650_WriteControl(&aip650e.ctrl);
    }

    /* 定时强制刷新所有显示寄存器。 */
#ifdef APP_PROJECT
    if (timer_base_Count(&_time) >= APP_DISPLAY_REFRESH_TIME_MS || System.logic.sleep_fast_display)
#else
    if (timer_base_Count(&_time) >= APP_DISPLAY_REFRESH_TIME_MS)
#endif
    {
        #ifdef APP_PROJECT
            if(System.logic.sleep_fast_display){System.logic.sleep_fast_display --;}
        #endif

        /* 强制更新显示控制寄存器。 */
        (void)aip650_WriteControl(&aip650e.ctrl);

        /* 依次更新所有 COM 显示段码。 */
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
//  Description: 将数字索引及功能图标转换为 AiP650E 显示段码
//  Param      : None
//  Return     : None
//  Others     : DIG1、DIG2 根据数字及字符索引查表；
//               超出段码表范围的索引对应空白显示；
//               DIG4 根据百位标志显示独立数字 1；
//               DIG3 组合雾化、风机、百分比及制冷图标
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
static void app_display_convert(void)
{
    /* 转换 DIG1 段码，非法索引关闭对应数码管。 */
    aip650e.show[0] =
        display.bit.showNum[1] >= sizeof(aip650e_seglist1)
        ? 0U : aip650e_seglist1[display.bit.showNum[1]];

    /* 转换 DIG2 段码，非法索引关闭对应数码管。 */
    aip650e.show[1] =
        display.bit.showNum[2] >= sizeof(aip650e_seglist2)
        ? 0U : aip650e_seglist2[display.bit.showNum[2]];

    /* 根据百位标志控制独立数字 1 对应的笔段。 */
    aip650e.show[3] = display.bit.showNum[0] == 1U ? 0x03U : 0U;

    /* 清除 DIG3 图标段码缓存。 */
    aip650e.show[2] = 0U;

    /* Bit0：雾化功能图标。 */
    aip650e.show[2] |= ((display.bit.mist != 0U)) << 0;

    /* Bit1：风机功能图标。 */
    aip650e.show[2] |= ((display.bit.fanIcon != 0U)) << 1;

    /* Bit2：电池百分比图标。 */
    aip650e.show[2] |= ((display.bit.percentageIcon != 0U)) << 2;

    /* Bit3～Bit5：制冷相关功能图标。 */
    aip650e.show[2] |= (display.bit.cooling & 0x07U) << 3;
}


/*******************************************************************************
//  Function   : app_display_showNum
//  Description: 将指定数值写入应用层数字显示缓存
//  Param      : num       - 待显示数值，范围 0～199
//               IsDisplay - 数字显示使能
//  Return     : None
//  Others     : 支持 0～199 的数字显示；
//               数值达到 100 时启用独立百位数字 1；
//               小于 10 时隐藏十位；
//               IsDisplay 为 false 或数值超过 199 时清空数字显示
//  Author     : Chen Liang 2026-10-23
*******************************************************************************/
static void app_display_showNum(uint8_t num, bool IsDisplay)
{
    if (IsDisplay && (num <= 199U))
    {
        /* 数值不小于 100 时显示独立百位数字 1。 */
        display.bit.showNum[0] = (num >= 100U);

        /* 数值不小于 10 时显示十位，否则关闭十位。 */
        display.bit.showNum[1] =
            num >= 10U ? (num / 10U) % 10U : APP_DISPLAY_NUM_BLANK;

        /* 原调试代码：始终显示十位，包括前导零。 */
        //display.bit.showNum[1] = (num / 10U) % 10U;

        /* 设置个位数字。 */
        display.bit.showNum[2] = num % 10U;
    }
    else
    {
        /* 关闭百位、十位及个位数字显示。 */
        display.bit.showNum[0] = 0U;
        display.bit.showNum[1] = APP_DISPLAY_NUM_BLANK;
        display.bit.showNum[2] = APP_DISPLAY_NUM_BLANK;
    }
}


#ifdef APP_PROJECT

/* Application display logic -----------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : app_display_fanmode
//  Description: 设置风机档位显示内容
//  Param      : fanmode - 待显示的风机档位数值
//  Return     : None
//  Others     : DIG1 显示字符 F；
//               DIG2 显示风机档位对 10 取模后的数字；
//               关闭独立百位数字
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_fanmode(uint8_t fanmode)
{
    /* 关闭独立百位。 */
    display.bit.showNum[0] = 0U;

    /* DIG1 显示字符 F。 */
    display.bit.showNum[1] = 10U;

    /* DIG2 显示当前风机档位。 */
    display.bit.showNum[2] = fanmode % 10U;
}


/*******************************************************************************
//  Function   : power_off_charging_detection
//  Description: 检测关机状态下的充电显示条件
//  Param      : None
//  Return     : true=满足充电显示条件，false=不满足条件
//  Others     : 设备处于关机状态；
//               USB 输入已连接；
//               电池状态为 CHARGING 或 FULL；
//               仅判断显示条件，不修改电池及系统运行状态
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static bool power_off_charging_detection()
{
    if (!System.logic.power
        && System.logic.usb_present
        && ((bms_battery.state == BAT_STATE_FULL) ||
            (bms_battery.state == BAT_STATE_CHARGING)))
    {
        return true;
    }

    return false;
}


/*******************************************************************************
//  Function   : power_off_low_battery_detection
//  Description: 检测开机状态下的低电量或功率限制显示条件
//  Param      : None
//  Return     : true=满足提示条件，false=不满足条件
//  Others     : 系统处于开机状态；
//               电池 SOC 低于 0.5%，或功率限制更新标志有效；
//               仅用于判断是否进入 SOC 提示显示；
//               不直接执行电池保护或系统关机
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static bool power_off_low_battery_detection()
{
    if (System.logic.power == 1 &&
        (bms_battery.soc_info.soc < 0.5 || System.logic.limit_update))
    {
        return true;
    }

    return false;
}


/*******************************************************************************
//  Function   : app_display_logic
//  Description: 根据系统运行状态更新正常显示内容及亮度
//  Param      : None
//  Return     : None
//  Others     : 开机时默认显示风机档位及运行图标；
//               关机时默认清除数字及运行图标；
//               有显示刷新标志或 SOC 尚未初始化时提高亮度；
//               无操作超过 10s 后降低显示亮度；
//               关机充电或开机低电量时闪烁显示 SOC；
//               SOC 尚未初始化时跳过充电及低电量提示处理
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_logic(void)
{
    static timer_base_t _timer     = {0};
    static timer_base_t _timer_soc = {0};
 
    if( bms_battery.soc_Init == false 
    && !(bms_battery.soc_info.soc < 0.5 || System.logic.limit_update)
    && (sleep_ctrl.rouse.bit.fan_btn || sleep_ctrl.rouse.bit.mist_btn))
    {
        if(sleep_ctrl.rouse.bit.fan_btn)
        {
            app_display_fanmode(FAN_MODE_TYPE_NUM - FAN_MODE_1);
            display.bit.fanIcon = true;
        }
        else
        {
            app_display_fanmode(FAN_MODE_0);
            display.bit.fanIcon = false;
        }
        display.bit.mist            = sleep_ctrl.rouse.bit.mist_btn;
        display.bit.percentageIcon  = false;
    }
    else if (System.logic.power)
    {
        /* 更新风机、雾化及百分比图标状态。 */
        display.bit.percentageIcon = false;
        display.bit.fanIcon        = (System.logic.fan_mode  != 0U);
        display.bit.mist           = (System.logic.mist_duty != 0U) || System.logic.mist_mode == MIST_MODE_CONTINUE;

        /*
         * 根据当前风机模式更新显示档位。
         * 使用模式总数减去当前风机模式作为显示数值。
         */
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
        /* 设备关机时关闭功能图标。 */
        display.bit.percentageIcon = false;
        display.bit.fanIcon        = false;
        display.bit.mist           = false;

        /* 默认关闭数字显示。 */
        app_display_showNum(0U, false);
    }

    /*
     * 检测显示操作标志及 SOC 初始化状态。
     * 需要更新显示时提高亮度并重置亮度计时器。
     */
    if (System.logic.display_flg || bms_battery.soc_Init == false)
    {
        timer_base_Rst(&_timer);

        System.logic.display_flg    = false;
        aip650e.ctrl.bit.brightness = BRIGHTNESS_7_LEVEL;
    }
    /* 无操作超过 10s 后降低显示亮度。 */
    else if (timer_base_Count(&_timer) > 10000U)
    {
        aip650e.ctrl.bit.brightness = BRIGHTNESS_1_LEVEL;
    }

    /* SOC 未初始化时，不进行充电或低电量提示。 */
    if (bms_battery.soc_Init == false)
    {
        timer_base_Rst(&_timer_soc);
        return;
    }

    /*
     * 关机充电或开机低电量提示。
     *
     * 1. 显示四舍五入后的 SOC；
     * 2. 启用百分比图标；
     * 3. SOC 未达到 100% 时按计时器闪烁显示；
     * 4. 根据提示类型设置显示亮度。
     */
    if (power_off_charging_detection() || power_off_low_battery_detection())
    {
        /* 更新电池 SOC 显示数值。 */
        app_display_showNum(bms_battery.soc_info.soc + 0.5, true);

        /* 启用百分比图标。 */
        display.bit.percentageIcon = true;

        /* SOC 未达到 100% 时进入闪烁显示。 */
        if (bms_battery.soc_info.soc + 0.5 < 100.0)
        {
            /* 前 500ms 关闭数字及百分比图标。 */
            if (timer_base_Count(&_timer_soc) < 500U)
            {
                app_display_showNum(0U, false);
                display.bit.percentageIcon = false;
            }
            /* 超过 1000ms 后重新开始显示周期。 */
            else if (timer_base_Count(&_timer_soc) > 1000U)
            {
                timer_base_Rst(&_timer_soc);
            }
        }

        /* 关机充电状态采用 2 级亮度，并请求显示刷新。 */
        if (!power_off_low_battery_detection())
        {
            aip650e.ctrl.bit.brightness = BRIGHTNESS_2_LEVEL;
            System.logic.display_flg    = true;
        }
        else
        {
            /* 开机低电量或功率限制提示采用 7 级亮度。 */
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
//  Others     : 分别检测电池欠压、电池过压、USB 过压、
//               USB 欠压、温度过高、电流过高及风机故障；
//               多个故障可同时存在；
//               不修改系统原始故障及保护状态
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static uint8_t app_display_faultCode(void)
{
    uint8_t fault = 0U;

    if (System.fault_hold.bit.batteryLow) {fault |= (1U << 0);}/* Bit0：电池欠压保护。     */
    if (System.fault_hold.bit.batteryHigh){fault |= (1U << 1);}/* Bit1：电池过压保护。     */
    if (System.fault_hold.bit.usbHigh)    {fault |= (1U << 2);}/* Bit2：USB 输入过压保护。 */
    if (System.fault_hold.bit.usbLow)     {fault |= (1U << 3);}/* Bit3：USB 输入欠压保护。 */
    if (System.fault_hold.bit.tempHigh)   {fault |= (1U << 4);}/* Bit4：温度过高保护。     */
    if (System.fault_hold.bit.currentHigh){fault |= (1U << 5);}/* Bit5：电流过高保护。     */
    if (System.err.bit.fan_err)           {fault |= (1U << 6);}/* Bit6：风机运行故障。     */

    return fault;
}


/*******************************************************************************
//  Function   : app_display_fault
//  Description: 按故障发生顺序执行故障代码闪烁显示
//  Param      : None
//  Return     : None
//  Others     : 使用队列记录故障的发生顺序；
//               新故障加入队尾；
//               已消除故障从队列移除；
//               始终优先显示最早发生且仍然有效的故障；
//               当显示故障变化时重新启动闪烁计时；
//               每 APP_DISPLAY_FAULT_BLINK_MS 切换一次显示状态；
//               设备关机时清除故障显示队列和计时状态；
//               不修改系统原始故障及保护锁存数据
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_fault(void)
{
    static timer_base_t _timer = {0};

    /* 当前有效故障队列，保存故障编号 1～APP_DISPLAY_FAULT_NUM。 */
    static uint8_t fault_queue[APP_DISPLAY_FAULT_NUM] = {0};

    /* 当前有效故障数量。 */
    static uint8_t fault_count = 0U;

    /* 上一次采样的故障位掩码。 */
    static uint8_t last_fault = 0U;

    /* 当前正在显示的故障编号，0 表示无故障。 */
    static uint8_t display_FaultCode = 0U;

    /* 故障代码显示阶段标志，true 为显示，false 为空白。 */
    static bool blink_flg = false;

    uint8_t curr_fault;
    uint8_t new_fault;
    uint8_t curr_FaultCode;
    uint8_t i;
    uint8_t j;

    /*
     * 系统关机时复位故障显示管理状态。
     * 不修改 System.fault_hold 和 System.err。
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

    /* 获取当前故障状态。 */
    curr_fault = app_display_faultCode();

    /* 检测本次新增故障，即故障位由 0 变为 1。 */
    new_fault = curr_fault & (uint8_t)(~last_fault);

    /*
     * 移除已经消除的故障。
     *
     * 使用双下标方式原地压缩队列，
     * 保留其余有效故障的原有发生顺序。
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
     * 将本轮新增故障加入队尾。
     *
     * 同一轮检测到多个新增故障时，
     * 按故障位编号从小到大的顺序入队。
     */
    for (i = 0U; i < APP_DISPLAY_FAULT_NUM; i++)
    {
        if (new_fault & (1U << i))
        {
            /* 防止故障队列越界。 */
            if (fault_count < APP_DISPLAY_FAULT_NUM)
            {
                fault_queue[fault_count++] = i + 1U;
            }
        }
    }

    /* 保存本轮故障位掩码，用于下一次检测新增故障。 */
    last_fault = curr_fault;

    /* 获取队首故障，队列为空时返回 0。 */
    curr_FaultCode = (fault_count > 0U) ? fault_queue[0] : 0U;

    /*
     * 当前显示故障发生变化时重新开始闪烁。
     * 新故障开始显示时首先进入亮显状态。
     */
    if (display_FaultCode != curr_FaultCode)
    {
        display_FaultCode = curr_FaultCode;
        blink_flg         = true;

        timer_base_Rst(&_timer);
    }

    /* 没有有效故障时退出故障代码显示。 */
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

    /*
     * 故障显示优先覆盖普通数字显示。
     * 先清空百位、十位及个位显示缓存。
     */
    display.bit.showNum[0] = 0U;
    display.bit.showNum[1] = APP_DISPLAY_NUM_BLANK;
    display.bit.showNum[2] = APP_DISPLAY_NUM_BLANK;

    /* 关闭百分比图标。 */
    display.bit.percentageIcon = false;

    /* 请求应用层刷新显示亮度及计时状态。 */
    System.logic.display_flg = true;

    /* 亮显阶段显示当前故障代码。 */
    if (blink_flg)
    {
        /* 显示故障字符，具体字符由段码索引宏决定。 */
        display.bit.showNum[1] = APP_DISPLAY_FAULT_CHAR;

        /* 故障编号从 1 开始，显示数字从 0 开始。 */
        display.bit.showNum[2] = display_FaultCode - 1U;
    }
}



/*******************************************************************************
//  Function   : app_display_soc
//  Description: 根据按键及显示请求切换 SOC 电量显示
//  Param      : None
//  Return     : None
//  Others     : 仅在设备开机状态下执行；
//               风机或雾化按键长按保持时显示当前 SOC；
//               display_soc_flg 有效时同样进入 SOC 显示；
//               关闭风机、雾化和制冷图标；
//               启用百分比图标并设置显示刷新标志
//  Author     : Chen Liang 2026-10-27
*******************************************************************************/
static void app_display_soc(void)
{
    static timer_base_t _timer = {0};
    
    /* 系统关机时不处理按键 SOC 显示。 */
    if (System.logic.power == false || bms_battery.soc_Init == false)
    {
        timer_base_Rst(&_timer);
        return;
    }

    if(System.logic.display_soc_flg)
    {
        if(timer_base_Count(&_timer) > 5000 || app_display_faultCode())
        {
            System.logic.display_soc_flg = false;
            timer_base_Rst(&_timer);
        }
    }

    /*
     * 判断是否需要显示电池 SOC：
     * 1. 风机按键长按保持；
     * 2. 雾化按键长按保持；
     * 3. 应用层主动请求 SOC 显示。
     */
    if ((botton_getEvent(BUTTON_ITEM_FAN)  == BUTTON_EVENT_LONG_PRESS_HOLD) ||
        (botton_getEvent(BUTTON_ITEM_MIST) == BUTTON_EVENT_LONG_PRESS_HOLD) ||
        (System.logic.display_soc_flg == true))
    {
        /* 显示四舍五入后的电池 SOC。 */
        app_display_showNum(bms_battery.soc_info.soc + 0.5, true);

        /* 设置 SOC 显示刷新标志。 */
        System.logic.display_flg = true;

        /* 只保留百分比图标。 */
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
//  Description: 根据 OTA 状态更新 Bootloader 显示内容
//  Param      : None
//  Return     : None
//  Others     : OTA START 状态显示 UP；
//               OTA PROGRAMMING 状态按 500ms 间隔闪烁 UP；
//               其他状态保留现有数字显示缓存；
//               关闭 Application 专用功能图标；
//               将显示亮度设置为 3 级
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

    /* 根据当前 OTA 状态选择显示内容。 */
    switch (param_ota_state())
    {
        case OTC_STATUS_START:
        {
            /* OTA 开始：固定显示 UP。 */
            display.bit.showNum[0] = 0U;
            display.bit.showNum[1] = 11U;   /* U */
            display.bit.showNum[2] = 12U;   /* P */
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
                /* 当前闪烁周期结束，重置计时器。 */
                timer_base_Rst(&_timer);
            }

            break;
        }

        default:
        {
            /* 其他 OTA 状态暂时保留原显示内容。 */
            break;
        }
    }

    /* Bootloader 固定使用 3 级显示亮度。 */
    aip650e.ctrl.bit.brightness = BRIGHTNESS_3_LEVEL;
}

#endif /* BOOT_PROJECT */


/* Display test ------------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : test_display_logic
//  Description: 数码管及功能图标显示测试
//  Param      : None
//  Return     : None
//  Others     : 当前通过条件编译禁用；
//               测试数字显示及功能图标；
//               按 200ms 周期切换部分测试内容；
//               函数末尾固定覆盖显示缓存为 188 和全部测试图标；
//               此功能仅用于开发调试
//  Author     : Chen Liang 2026-11-02
*******************************************************************************/
#if 0
static void test_display_logic(void)
{
    static timer_base_t _timer = {0};
    static int Cnt = 0;

    if (System.logic.power == 0)
    {
        /* 设备关机时关闭所有测试显示。 */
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
        /* 每 200ms 更新一次测试显示内容。 */
        if (timer_base_Timing(&_timer, 200))
        {
            Cnt++;

            /* 清除上一次测试内容。 */
            display.bit.percentageIcon = false;
            display.bit.fanIcon        = false;
            display.bit.mist           = false;
            display.bit.cooling        = false;

            app_display_showNum(0U, false);

            /* 根据测试阶段更新显示内容。 */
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

    /*
     * 固定显示测试内容。
     * 当前语句会覆盖前面部分动态测试结果。
     */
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
//  Others     : 初始化底层 AiP650E 显示驱动；
//               写入默认显示控制参数；
//               不直接执行应用层显示逻辑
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
//  Description: 执行显示应用层周期任务
//  Param      : None
//  Return     : None
//  Others     : APP_PROJECT：更新正常显示、故障显示及 SOC 显示；
//               BOOT_PROJECT：根据 OTA 状态更新显示；
//               将应用层数字和功能图标转换为硬件段码；
//               最后同步 AiP650E 显示 RAM 及控制寄存器
//  Author     : Chen Liang 2026-11-02
*******************************************************************************/
void app_display_task(void)
{
#ifdef APP_PROJECT
    /* 更新正常运行状态、风机档位和亮度。 */
    app_display_logic();

    /* 根据当前故障队列更新故障代码显示。 */
    app_display_fault();

    /* 根据按键长按及主动显示请求更新 SOC 显示。 */
    app_display_soc();
#endif

#ifdef BOOT_PROJECT
    /* 更新 Bootloader OTA 升级显示。 */
    boot_display_logic();
#endif

    /* 将数字、字符及功能图标转换为 AiP650E 段码。 */
    app_display_convert();

    /* 同步显示数据及控制寄存器。 */
    app_display_dev();
}
