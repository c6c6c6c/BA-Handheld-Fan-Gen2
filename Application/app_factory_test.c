
/**
 ***********************************************************************************************************************
 * @file    app_factory_test.c
 * @brief   工厂产测模式管理，实现进入退出、故障检测、功能测试及结果管理
 * @author  Leo Chen
 * @version 1.0.0
 * @date    2026-12-23
 ***********************************************************************************************************************
 * @copyright Copyright (c) 1999-2025 ShenZhen H&T Control Technology Co., Ltd. All rights reserved.
 ***********************************************************************************************************************
 */

/* Includes ----------------------------------------------------------------------------------------------------------*/

#include "app_factory_test.h"
#include "app_protect.h"
#include "app_logic.h"
#include "app_bms.h"

#include "timer_base.h"
#include "button.h"

/* Macro -------------------------------------------------------------------------------------------------------------*/

/** 产测模式 USB 插入有效时间窗口，单位 ms */
#define FACTORY_TEST_USB_WINDOW_MS         10000U

/** 产测模式风扇按键长按判定时间，单位 ms */
#define FACTORY_TEST_FAN_PRESS_TIME_MS     2000U

/** 风机各档位到达目标 PWM 后的运行时间，单位 ms */
#define FACTORY_TEST_FAN_RUN_TIME_MS       2000U

/** 雾化连续模式测试时间，单位 ms */
#define FACTORY_TEST_MIST_CONTINUE_MS      5000U

/** 雾化脉冲模式测试时间，单位 ms */
#define FACTORY_TEST_MIST_PULSATING_MS     5000U


/* Variables ---------------------------------------------------------------------------------------------------------*/

/**
 * @brief 工厂产测模式运行状态
 * @note  保存产测进入标志、测试结果、故障信息及功能测试完成状态。
 */
factory_test_t factory_test;


/* Private functions -------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : app_factory_test_fault_check
//  Description: 检测并记录工厂产测期间的系统故障
//  Param      : None
//  Return     : None
//  Others     : 读取系统当前故障及异常状态；
//               检测到故障时将产测结果设置为 FAULT；
//               保存系统故障及异常位掩码；
//               故障结果保持锁存，不因故障恢复自动变成 PASS；
//               不清除系统原始保护及故障状态
//  Author     : Chen Liang 2026-12-23
*******************************************************************************/
static void app_factory_test_fault_check(void)
{
    /* 无系统故障时不修改当前产测结果。 */
    if ((System.err.data == 0U) && (System.fault_hold.data == 0U))
    {
        return;
    }

    /* 锁存本次产测故障结果。 */
    factory_test.result = FACTORY_RESULT_FAULT;

    /* 累计记录产测期间出现过的故障位。 */
    factory_test.err.data   |= System.err.data;
    factory_test.fault.data |= System.fault_hold.data;
}


/*******************************************************************************
//  Function   : app_factory_fan_test
//  Description: 执行风机产测项目并判断测试是否完成
//  Param      : None
//  Return     : true=风机测试通过，false=尚未通过
//  Others     : 仅在产测结果为 WAIT 时执行；
//               已通过的测试保持完成状态；
//               预留风机启动、转速稳定及反馈检测逻辑；
//               不应仅凭风机模式非零判定测试通过；
//               实际通过条件需要根据产测规格确定
//  Author     : Chen Liang 2026-12-23
*******************************************************************************/
static bool app_factory_fan_test(void)
{
    static timer_base_t _timer = {0};
    /* 风机测试已经通过，无需重复执行。 */
    /*
     * TODO：风机产测逻辑。
     *
     * 1. 设置需要测试的风机档位；
     * 2. 等待风机完成启动及 PWM 渐变；
     * 3. 检查反馈转速是否有效；
     * 4. 判断转速是否位于允许范围；
     * 5. 满足持续稳定时间后返回 true；
     * 6. 测试超时或异常时记录对应测试故障。
     */
    switch (factory_test.fan_state)
    {
        case 0:
            factory_test.fan_mode  = FAN_MODE_1;
            factory_test.fan_state = 1;
        break;
        case 1:
            if(fan.ramp.realPwm == fan.ramp.tagrtPwm && fan.ramp.tagrtPwm)
            {
                timer_base_Rst(&_timer);
                factory_test.fan_state = 2; 
            }
        break;
        case 2:
			if(fan.ramp.realPwm != fan.ramp.tagrtPwm)
			{
				factory_test.fan_state = 1;
			}
            else if (timer_base_Count(&_timer) > FACTORY_TEST_FAN_RUN_TIME_MS)
            {
                factory_test.fan_state = 3;
            }
        break;
        case 3:
            factory_test.fan_mode --;
            factory_test.fan_state = (factory_test.fan_mode == FAN_MODE_0) ? 4 : 1;
        break;
    default:
        factory_test.fan_mode = FAN_MODE_0;
        return true;
    }

    return false;
}


/*******************************************************************************
//  Function   : app_factory_mist_test
//  Description: 执行雾化产测项目并判断测试是否完成
//  Param      : None
//  Return     : true=雾化测试通过，false=尚未通过
//  Others     : 仅在产测结果为 WAIT 时执行；
//               已通过的测试保持完成状态；
//               预留雾化启动、追频及工作状态检测；
//               实际通过条件需要根据雾化控制接口确定
//  Author     : Chen Liang 2026-12-23
*******************************************************************************/
static bool app_factory_mist_test(void)
{
    static timer_base_t _timer = {0};

    /*
     * TODO：雾化产测逻辑。
     *
     * 1. 设置待测试的雾化运行模式；
     * 2. 等待雾化启动及追频稳定；
     * 3. 检查雾化驱动工作状态；
     * 4. 判断实际反馈是否满足规格；
     * 5. 满足持续稳定时间后返回 true；
     * 6. 测试超时或异常时记录对应测试故障。
     */

     switch(factory_test.mist_state)
     {
        case 0:
            factory_test.mist_mode = MIST_MODE_CONTINUE;
            timer_base_Rst(&_timer);
            factory_test.mist_state = 1;
        break;

        case 1:
            if (timer_base_Count(&_timer) > FACTORY_TEST_MIST_CONTINUE_MS)
            {
                factory_test.mist_state = 2;
            }
        break;

        case 2:
            factory_test.mist_mode = MIST_MODE_PULSATING;
            timer_base_Rst(&_timer);
            factory_test.mist_state = 3;
        break;

        case 3:
            if (timer_base_Count(&_timer) > FACTORY_TEST_MIST_PULSATING_MS)
            {
                factory_test.mist_state = 4;
            }
        break;

        default: 
            factory_test.mist_mode = MIST_MODE_CLOSE;
            return true;
     }

    return false;
}


/*******************************************************************************
//  Function   : app_factory_test_enter
//  Description: 检测工厂产测模式进入条件
//  Param      : None
//  Return     : None
//  Others     : 仅在系统关机状态下允许进入产测；
//               USB 插入后累计有效连接时间；
//               风扇按键连续按下超过 2s；
//               USB 插入时间小于 10s 时允许进入；
//               满足条件后初始化产测状态及测试结果；
//               本函数由 1ms 周期任务调用
//  Author     : Chen Liang 2026-12-22
*******************************************************************************/
static void app_factory_test_enter(void)
{
    static uint16_t usb_insert_cnt   = 0U;
    static uint16_t fan_btn_pass_cnt = 0U;

    /* 系统开机时禁止进入产测模式。 */
    if (System.logic.power != false  && bms_battery.soc_Init == false)
    {
        usb_insert_cnt   = 0U;
        fan_btn_pass_cnt = 0U;
        return;
    }

    /* 已经进入产测模式时不重复检测。 */
    if (factory_test.enter_flg)
    {
        return;
    }

    /* USB 拔出后清除所有进入条件计数。 */
    if (System.logic.usb_present == false)
    {
        usb_insert_cnt   = 0U;
        fan_btn_pass_cnt = 0U;
        return;
    }

    /* 累计 USB 插入时间，达到窗口上限后停止计数。 */
    if (usb_insert_cnt < FACTORY_TEST_USB_WINDOW_MS)
    {
        usb_insert_cnt++;
    }

    /* 累计风机按键连续按下时间。 */
    if (botton_getCurrState(BUTTON_ITEM_FAN) == BUTTON_PRESS)
    {
        if (fan_btn_pass_cnt <= FACTORY_TEST_FAN_PRESS_TIME_MS)
        {
            fan_btn_pass_cnt++;
        }
    }
    else
    {
        /* 风机按键松开后重新开始长按计时。 */
        fan_btn_pass_cnt = 0U;
    }

    /*
     * 判断进入产测模式的条件：
     *
     * 1. 系统处于关机状态；
     * 2. USB 已插入且插入时间小于 10s；
     * 3. 风机按键连续按下超过 2s。
     */
    if ((usb_insert_cnt < FACTORY_TEST_USB_WINDOW_MS) && (fan_btn_pass_cnt > FACTORY_TEST_FAN_PRESS_TIME_MS))
    {
        /* 初始化产测模式运行状态。 */
        factory_test.enter_flg           = true;
        factory_test.result              = FACTORY_RESULT_WAIT;

        /* 清除上一次产测的故障记录。 */
        factory_test.err.data            = 0U;
        factory_test.fault.data          = 0U;

        /* 清除上一次产测完成状态。 */
        factory_test.fan_run_completion  = false;
        factory_test.mist_run_completion = false;

        /*
         * 从当前配置的测试档位开始。
         * fan_mode 和 mist_mode 由产测配置或测试逻辑维护。
         */
        factory_test.fan_state           = 0U;
        factory_test.mist_state          = 0U;
    }
}


/*******************************************************************************
//  Function   : app_factory_test_exit
//  Description: 检测工厂产测模式退出条件
//  Param      : None
//  Return     : None
//  Others     : 当前未进入产测模式时直接返回；
//               USB 拔出后退出产测模式；
//               退出时停止风机和雾化负载；
//               保留本次测试结果及故障记录，供后续读取；
//               不清除系统原始故障状态
//  Author     : Chen Liang 2026-12-23
*******************************************************************************/
static void app_factory_test_exit(void)
{
    /* 未进入产测模式时无需执行退出处理。 */
    if (factory_test.enter_flg == false)
    {
        return;
    }

    /* USB 保持连接时继续产测。 */
    if (System.logic.usb_present)
    {
        return;
    }

    /* 退出时撤销风机和雾化运行请求。 */
    fan_set_speedmode(FAN_MODE_0);
    app_mist_setMode(MIST_MODE_CLOSE);

    /* 清除产测模式进入标志。 */
    factory_test.enter_flg = false;
}


/*******************************************************************************
//  Function   : app_factory_test_logic
//  Description: 执行工厂产测模式功能控制
//  Param      : None
//  Return     : None
//  Others     : 未进入产测模式时直接返回；
//               检查系统故障并锁存产测故障信息；
//               WAIT 状态下执行风机及雾化功能测试；
//               两项功能测试均通过后设置 PASS；
//               PASS 或 FAULT 状态下停止测试负载；
//               不自动清除已经锁存的产测故障结果
//  Author     : Chen Liang 2026-12-23
*******************************************************************************/
static void app_factory_test_logic(void)
{
    /* 未进入产测模式时直接返回。 */
    if (factory_test.enter_flg == false)
    {
        return;
    }

    /* 检测并记录系统故障。 */
    app_factory_test_fault_check();

    /*
     * 非 WAIT 状态不允许继续运行测试负载。
     * 包括 PASS 和 FAULT 两种终止状态。
     */
    if (factory_test.result != FACTORY_RESULT_WAIT)
    {
        fan_set_speedmode(FAN_MODE_0);
        app_mist_setMode(MIST_MODE_CLOSE);
        return;
    }

    /* 执行风机功能测试。 */
    factory_test.fan_run_completion  = app_factory_fan_test();

    /* 执行雾化功能测试。 */
    factory_test.mist_run_completion = app_factory_mist_test();
    
    /*
     * 两项测试全部通过后，设置产测结果为 PASS。
     */
    if (factory_test.fan_run_completion && factory_test.mist_run_completion)
    {
        factory_test.result = FACTORY_RESULT_PASS;
    }

    /*
     * 产测尚未完成，更新风机及雾化测试运行模式。
     */
    fan_set_speedmode(factory_test.fan_mode);
    app_mist_setMode(factory_test.mist_mode);
}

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
uint8_t app_factory_test_faultCode(void)
{
    uint8_t fault = 0U;

    if (factory_test.fault.bit.batteryHigh)
    {
        fault |= (1U << 0);
    }

    if (factory_test.fault.bit.usbHigh)
    {
        fault |= (1U << 1);
    }

    if (factory_test.fault.bit.usbLow)
    {
        fault |= (1U << 2);
    }

    if (factory_test.fault.bit.tempHigh)
    {
        fault |= (1U << 3);
    }

    if (factory_test.fault.bit.currentHigh)
    {
        fault |= (1U << 4);
    }

    if (factory_test.err.bit.fan_err)
    {
        fault |= (1U << 5);
    }

    if (factory_test.fault.bit.batteryLow)
    {
        fault |= (1U << 6);
    }

    return fault;
}

/* Exported functions ------------------------------------------------------------------------------------------------*/
/*******************************************************************************
//  Function   : app_factory_test_run
//  Description: 执行工厂产测模式周期管理任务
//  Param      : None
//  Return     : None
//  Others     : 优先检测产测模式退出条件；
//               未进入产测时检查进入条件；
//               产测有效时执行故障及功能测试；
//               本函数需要由 1ms 周期任务调用
//  Author     : Chen Liang 2026-12-22
*******************************************************************************/
void app_factory_test_run(void)
{
    /* 检测产测模式退出条件。 */
    app_factory_test_exit();

    /* 未进入产测模式时检测进入条件。 */
    if (factory_test.enter_flg == false)
    {
        app_factory_test_enter();
    }

    /* 产测模式有效时执行测试任务。 */
    if (factory_test.enter_flg)
    {
        app_factory_test_logic();
    }
}
