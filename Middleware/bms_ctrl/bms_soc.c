
/**
 ***********************************************************************************************************************
 * @file    bms_soc.c
 * @brief   电池 SOC 估算，实现 OCV 插值、库仑积分、动态补偿及端点校正
 ***********************************************************************************************************************
 */

/* Includes ----------------------------------------------------------------------------------------------------------*/

#include "bms_soc.h"

#include <float.h>


/* Constants ---------------------------------------------------------------------------------------------------------*/

/**
 * @brief 默认电池 OCV-SOC 及参考充电电流映射表
 * @note  voltage_v         : 静置开路电压，单位 V
 *        soc_permille      : SOC 千分比，范围 0~1000
 *        charge_current_ma : 参考充电电流，单位 mA
 *
 *        OCV-SOC 用于电池静置状态下的电量估算。
 *        充电电流数据来自充电测试曲线，仅作为参考。
 *
 *        注意：
 *        充电时的电池端电压与静置开路电压不同，
 *        两组数据并不具有严格的一一对应关系。
 */
// static const BmsSocOcvPoint s_ocv_table[] =
// {
//     /* Voltage     SOC      Charge(mA) */
//     {3.1500f,       0U,      2400U},
//     {3.2000f,      50U,      2400U},
//     {3.3250f,     100U,      2395U},
//     {3.3650f,     150U,      2394U},
//     {3.4150f,     200U,      2394U},
//     {3.4550f,     250U,      2394U},
//     {3.5000f,     300U,      2394U},
//     {3.5600f,     350U,      2393U},
//     {3.6100f,     400U,      2394U},
//     {3.6600f,     450U,      2396U},
//     {3.7000f,     500U,      2397U},
//     {3.7600f,     550U,      2399U},
//     {3.8100f,     600U,      2400U},
//     {3.8800f,     650U,      2376U},
//     {3.9500f,     700U,      2268U},
//     {3.9650f,     750U,      2234U},
//     {4.0350f,     800U,      2089U},
//     {4.0700f,     850U,      2013U},
//     {4.0850f,     900U,      1978U},
//     {4.1000f,     950U,      1943U},
//     {4.1300f,    1000U,      1797U}
// };
static const BmsSocOcvPoint s_ocv_table[] =
{
    /* Voltage     SOC      Charge(mA) */
    {3.1500f,       0U,      2400U},
    {3.2195f,      50U,      2400U},
    {3.2926f,     100U,      2395U},
    {3.3648f,     150U,      2394U},
    {3.4249f,     200U,      2394U},
    {3.4843f,     250U,      2394U},
    {3.5277f,     300U,      2394U},
    {3.5855f,     350U,      2393U},
    {3.6449f,     400U,      2394U},
    {3.6953f,     450U,      2396U},
    {3.7419f,     500U,      2397U},
    {3.7816f,     550U,      2399U},
    {3.8119f,     600U,      2400U},
    {3.8421f,     650U,      2376U},
    {3.8971f,     700U,      2268U},
    {3.9574f,     750U,      2234U},
    {3.9964f,     800U,      2089U},
    {4.0130f,     850U,      2013U},
    {4.0249f,     900U,      1978U},
    {4.0414f,     950U,      1943U},
    {4.1300f,    1000U,      1797U}
};

/* Macro -------------------------------------------------------------------------------------------------------------*/

/** 默认 OCV-SOC 标定表的有效数据点数量 */
#define BMS_SOC_OCV_POINT_COUNT    (sizeof(s_ocv_table) / sizeof(s_ocv_table[0]))


s_soc_t s_soc = {0};

/* Private functions -------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : bms_soc_clamp
//  Description: 将输入数值限制在 0～maximum 范围内
//  Param      : value   - 待限幅数值
//               maximum - 最大允许值
//  Return     : 限幅后的数值
//  Others     : 小于 0 时返回 0；
//               大于 maximum 时返回 maximum
//  Author     : Chen Liang 2026-10-16
*******************************************************************************/
static float bms_soc_clamp(float value, float maximum)
{
    if (value < 0.0f)
    {
        return 0.0f;
    }

    return (value > maximum) ? maximum : value;
}


/*******************************************************************************
//  Function   : bms_soc_abs
//  Description: 计算浮点数的绝对值
//  Param      : value - 输入数值
//  Return     : 输入数值的绝对值
//  Others     : 用于电流、SOC 及电压变化量判断
//  Author     : Chen Liang 2026-10-16
*******************************************************************************/
float bms_soc_abs(float value)
{
    return (value < 0.0f) ? -value : value;
}


/*******************************************************************************
//  Function   : bms_soc_add_time
//  Description: 对毫秒计时器执行饱和累加
//  Param      : elapsed - 当前累计时间，单位 ms
//               delta   - 本次增加的时间，单位 ms
//  Return     : 累加后的时间
//  Others     : 累加超过 UINT32_MAX 时返回 UINT32_MAX；
//               用于静置及放空条件的连续时间统计
//  Author     : Chen Liang 2026-10-16
*******************************************************************************/
static uint32_t bms_soc_add_time(uint32_t elapsed, uint32_t delta)
{
    return (elapsed > UINT32_MAX - delta) ? UINT32_MAX : elapsed + delta;
}


/*******************************************************************************
//  Function   : bms_soc_add_total
//  Description: 累加历史充放电电量并保存不足 1mAh 的小数部分
//  Param      : total     - 历史累计电量，单位 mAh
//               fraction  - 不足 1mAh 的小数累计值
//               delta_mah - 本次增加的电量，单位 mAh
//  Return     : None
//  Others     : 使用小数累计避免高频积分时丢失电量；
//               完整整数部分累加至 total；
//               超过 UINT32_MAX 时执行饱和处理
//  Author     : Chen Liang 2026-10-16
*******************************************************************************/
static void bms_soc_add_total(uint32_t *total, double *fraction, double delta_mah)
{
    uint32_t whole;

    /* 累计量已达到最大值，或本次增量无效时退出。 */
    if ((*total == UINT32_MAX) || (delta_mah <= 0.0f))
    {
        return;
    }

    /* 累加本次电量增量。 */
    *fraction += delta_mah;

    /* 不足 1mAh 的部分继续保留在 RAM 中。 */
    if (*fraction < 1.0f)
    {
        return;
    }

    /* 检查整数累计量是否即将溢出。 */
    if (*fraction >= (double)(UINT32_MAX - *total))
    {
        *total    = UINT32_MAX;
        *fraction = 0.0f;
        return;
    }

    /* 提取完整的整数 mAh。 */
    whole = (uint32_t)*fraction;

    /* 更新历史电量并保留小数部分。 */
    *total    += whole;
    *fraction -= (double)whole;
}


/*******************************************************************************
//  Function   : bms_soc_config_valid
//  Description: 检查 SOC 电池配置参数是否有效
//  Param      : config - 电池配置参数指针
//  Return     : true=配置有效，false=配置无效
//  Others     : 检查设计容量、电压阈值、静置条件和积分倍率；
//               满充电压必须大于放电截止电压；
//               充放电修正倍率允许范围为 0～10，不包含 0
//  Author     : Chen Liang 2026-10-16
*******************************************************************************/
static bool bms_soc_config_valid(const battery_config_t *config)
{
    return (config != NULL)
        && (config->design_capacity_mah  >  0.0f)
        && (config->cutoff_voltage_v     >  0.0f)
        && (config->rest_current_ma      >= 0.0f)
        && (config->rest_dvdt_v_per_s    >= 0.0f)
        && (config->design_capacity_mah  < FLT_MAX)
        && (config->cutoff_voltage_v     < FLT_MAX)
        && (config->full_voltage_v       < FLT_MAX)
        && (config->rest_current_ma      < FLT_MAX)
        && (config->rest_dvdt_v_per_s    < FLT_MAX)
        && (config->full_voltage_v       > config->cutoff_voltage_v)
        && (config->charge_efficiency    >  0.0f)
        && (config->discharge_efficiency >  0.0f)
        && (config->charge_efficiency    <= 10.0f)
        && (config->discharge_efficiency <= 10.0f);
}


/* Exported functions ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : bms_soc_from_ocv
//  Description: 根据 OCV 标定曲线估算电池 SOC
//  Param      : voltage_v - 电池开路电压，单位 V
//  Return     : 估算 SOC，单位 %；输入无效时返回 0
//  Others     : 使用二分查找定位相邻电压标定点；
//               使用线性插值计算 SOC；
//               输入超过曲线范围时返回对应端点；
//               该函数不判断输入电压是否满足静置条件
//  Author     : Chen Liang 2026-10-16
*******************************************************************************/
float bms_soc_from_ocv(float voltage_v)
{
    size_t lo = 0U;
    size_t hi = BMS_SOC_OCV_POINT_COUNT - 1U;
    float fraction;
    float permille;

    /* 排除无效电压，包括负值、零、NaN 和无穷大。 */
    if (!(voltage_v > 0.0f) || !(voltage_v < FLT_MAX))
    {
        return 0.0f;
    }

    /* 低于最低标定电压时返回表格最低 SOC。 */
    if (voltage_v <= s_ocv_table[lo].voltage_v)
    {
        return (float)s_ocv_table[lo].soc_permille / BMS_SOC_PERMILLE_PER_PERCENT;
    }

    /* 高于最高标定电压时返回表格最高 SOC。 */
    if (voltage_v >= s_ocv_table[hi].voltage_v)
    {
        return (float)s_ocv_table[hi].soc_permille / BMS_SOC_PERMILLE_PER_PERCENT;
    }

    /*
     * 二分查找输入电压所在的相邻标定区间。
     *
     * 最终满足：
     * table[lo].voltage <= voltage_v < table[hi].voltage
     */
    while ((hi - lo) > 1U)
    {
        size_t mid = lo + (hi - lo) / 2U;

        if (s_ocv_table[mid].voltage_v <= voltage_v)
        {
            lo = mid;
        }
        else
        {
            hi = mid;
        }
    }

    /* 计算输入电压在相邻标定点之间的位置比例。 */
    fraction = (voltage_v - s_ocv_table[lo].voltage_v) /
               (s_ocv_table[hi].voltage_v - s_ocv_table[lo].voltage_v);

    /* 根据相邻 SOC 千分比执行线性插值。 */
    permille = (float)s_ocv_table[lo].soc_permille +
               fraction * ((float)s_ocv_table[hi].soc_permille -
                           (float)s_ocv_table[lo].soc_permille);

    /* 将 SOC 千分比转换为百分比。 */
    return permille / BMS_SOC_PERMILLE_PER_PERCENT;
}


/*******************************************************************************
//  Function   : bms_soc_from_voltage
//  Description: 根据 SOC 反向插值计算对应的 OCV 电压
//  Param      : soc_percent - SOC 百分比，范围 0～100
//  Return     : 对应 OCV 电压，单位 V；输入无效时返回 0
//  Others     : 将 SOC 转换为千分比；
//               使用二分查找定位相邻 SOC 标定点；
//               通过线性插值计算开路电压；
//               超出表格范围时返回对应端点电压
//  Author     : Chen Liang 2026-12-02
*******************************************************************************/
float bms_soc_from_voltage(float soc_percent)
{
    size_t lo = 0U;
    size_t hi = BMS_SOC_OCV_POINT_COUNT - 1U;
    float soc_permille;
    float fraction;

    /* 排除负值、NaN 及无穷大等无效输入。 */
    if (!(soc_percent >= 0.0f) || !(soc_percent < FLT_MAX))
    {
        return 0.0f;
    }

    /* SOC 百分比转换为千分比。 */
    soc_permille = soc_percent * BMS_SOC_PERMILLE_PER_PERCENT;

    /* SOC 小于最低标定点时返回最低 OCV。 */
    if (soc_permille <= (float)s_ocv_table[lo].soc_permille)
    {
        return s_ocv_table[lo].voltage_v;
    }

    /* SOC 大于最高标定点时返回最高 OCV。 */
    if (soc_permille >= (float)s_ocv_table[hi].soc_permille)
    {
        return s_ocv_table[hi].voltage_v;
    }

    /* 二分查找 SOC 所在的相邻标定区间。 */
    while ((hi - lo) > 1U)
    {
        size_t mid = lo + (hi - lo) / 2U;

        if ((float)s_ocv_table[mid].soc_permille <= soc_permille)
        {
            lo = mid;
        }
        else
        {
            hi = mid;
        }
    }

    /* 计算当前 SOC 在相邻标定点之间的比例。 */
    fraction = (soc_permille - (float)s_ocv_table[lo].soc_permille) /
               ((float)s_ocv_table[hi].soc_permille -
                (float)s_ocv_table[lo].soc_permille);

    /* 根据 SOC 反向线性插值得到对应开路电压。 */
    return s_ocv_table[lo].voltage_v +
           fraction * (s_ocv_table[hi].voltage_v - s_ocv_table[lo].voltage_v);
}


/*******************************************************************************
//  Function   : bms_soc_get_charge_current
//  Description: 根据 SOC 查询参考充电电流
//  Param      : soc - 当前 SOC 千分比，范围 0～1000
//  Return     : 参考充电电流，单位 mA
//  Others     : 输入低于标定范围时返回首项电流；
//               输入高于标定范围时返回末项电流；
//               区间内使用线性插值；
//               返回值是模型参考电流，不是实时测量电流
*******************************************************************************/
float bms_soc_get_charge_current(uint16_t soc)
{
    uint32_t i;
    const uint32_t count = sizeof(s_ocv_table) / sizeof(s_ocv_table[0]);

    /* SOC 不高于最低标定点时返回首项电流。 */
    if (soc <= s_ocv_table[0].soc_permille)
    {
        return (float)s_ocv_table[0].charge_current_ma;
    }

    /* SOC 不低于最高标定点时返回末项电流。 */
    if (soc >= s_ocv_table[count - 1U].soc_permille)
    {
        return (float)s_ocv_table[count - 1U].charge_current_ma;
    }

    /* 查找 SOC 所在区间并进行线性插值。 */
    for (i = 1U; i < count; i++)
    {
        if (soc <= s_ocv_table[i].soc_permille)
        {
            const BmsSocOcvPoint *p0 = &s_ocv_table[i - 1U];
            const BmsSocOcvPoint *p1 = &s_ocv_table[i];

            /* 获取相邻标定点之间的 SOC 差值。 */
            uint16_t soc_diff =
                p1->soc_permille - p0->soc_permille;

            /* 防止相邻标定点的 SOC 相同导致除零。 */
            if (soc_diff == 0U)
            {
                return (float)p0->charge_current_ma;
            }

            /* 对参考充电电流执行线性插值。 */
            return (float)p0->charge_current_ma +
                   ((float)p1->charge_current_ma -
                    (float)p0->charge_current_ma) *
                   ((float)(soc - p0->soc_permille) / (float)soc_diff);
        }
    }

    /* 未命中区间时返回最后一个标定点的电流。 */
    return (float)s_ocv_table[count - 1U].charge_current_ma;
}


/*******************************************************************************
//  Function   : bms_soc_init
//  Description: 初始化电池 SOC 估算模块
//  Param      : battery             - 电池运行数据对象
//               initial_soc_percent - 初始 SOC，单位 %
//  Return     : true=初始化成功，false=初始化失败
//  Others     : 检查配置和初始 SOC 的有效性；
//               绑定电池对象及配置指针；
//               根据初始 SOC 计算剩余容量；
//               清除静置、放空及电量小数累计状态；
//               将初始化结果同步到电池运行数据
//  Author     : Chen Liang 2026-10-16
*******************************************************************************/
bool bms_soc_init(bms_battery_t *battery, float initial_soc_percent)
{
    /* 检查电池对象、配置参数及初始 SOC 是否有效。 */
    if ((battery == NULL)
    || !bms_soc_config_valid(battery->configInfo)
    || !(initial_soc_percent >= 0.0f)
    || !(initial_soc_percent <= BMS_SOC_PERCENT_FULL))
    {
        return false;
    }

    /* 绑定电池运行对象及配置对象。 */
    s_soc.owner  = battery;
    s_soc.config = battery->configInfo;

    /* 清除连续静置及放空时间计数。 */
    s_soc.rest_ms  = 0U;
    s_soc.empty_ms = 0U;

    /*
     * 根据初始 SOC 计算剩余容量。
     *
     * remaining_capacity = design_capacity × SOC / 100
     */
    s_soc.remaining_capacity_mah = (double)battery->configInfo->design_capacity_mah * ((double)initial_soc_percent / (double)BMS_SOC_PERCENT_FULL);

    /* 清除电压稳定性检测及库仑积分小数累计状态。 */
    s_soc.last_voltage_v         = 0.0f;
    s_soc.charge_fraction_mah    = 0.0;
    s_soc.discharge_fraction_mah = 0.0;
    s_soc.has_last_voltage       = false;

    /* 同步对外可见的初始 SOC 及剩余容量。 */
    battery->soc_info.soc = initial_soc_percent;
    battery->soc_info.remaining_capacity_mah = (float)s_soc.remaining_capacity_mah;

    return true;
}


/* Private functions -------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : bms_soc_discharge_efficiency
//  Description: 根据主 SOC 与补偿 SOC 的偏差计算放电积分倍率
//  Param      : config   - 电池配置参数
//               soc_info - 当前电池 SOC 运行数据
//  Return     : 放电库仑积分修正倍率
//  Others     : 以配置的放电倍率作为基准；
//               根据主 SOC 与补偿 SOC 的差值动态修正；
//               修正增益为 1.75；
//               结果不大于 0 时限制为 0.0001；
//               此倍率直接作用于放电电量消耗
//  Author     : Chen Liang 2026-10-16
*******************************************************************************/
static double bms_soc_discharge_efficiency(const battery_config_t *config, battery_soc_t *soc_info)
{
    /* 获取配置中的基础放电修正倍率。 */
    double discharge_efficiency = (double)config->discharge_efficiency;

    /* 根据主 SOC 与补偿参考 SOC 的偏差动态修正倍率。 */
    discharge_efficiency += ((soc_info->soc - s_soc.coeff_soc) * 1.25);

    /* 防止倍率为零或负值。 */
    if (discharge_efficiency <= 0)
    {
        discharge_efficiency = 0.0000;
    }

    return discharge_efficiency;
}


/*******************************************************************************
//  Function   : bms_soc_charge_efficiency
//  Description: 根据补偿 SOC 与主 SOC 的偏差计算充电积分倍率
//  Param      : config   - 电池配置参数
//               soc_info - 当前电池 SOC 运行数据
//               battery  - 电池运行对象，当前实现未使用
//  Return     : 充电库仑积分修正倍率
//  Others     : 以配置的充电倍率作为基准；
//               根据补偿 SOC 与主 SOC 的差值动态修正；
//               修正增益为 1.75；
//               结果不大于 0 时限制为 0.0001；
//               此倍率直接作用于充电电量累计
//  Author     : Chen Liang 2026-11-25
*******************************************************************************/
static double bms_soc_charge_efficiency(
    const battery_config_t *config,
    battery_soc_t *soc_info,
    bms_battery_t *battery)
{
    /* 获取配置中的基础充电修正倍率。 */
    double charge_efficiency = (double)config->charge_efficiency;
	
	if(battery->current_ma < 150 && (s_soc.coeff_soc - soc_info->soc) > 5.0)
	{
		return charge_efficiency;
	}

    /* 根据补偿 SOC 与主 SOC 的差值修正充电积分速度。 */
    charge_efficiency += ((s_soc.coeff_soc - soc_info->soc) * 1.75);

    /* 防止倍率为零或负值。 */
    if (charge_efficiency <= 0)
    {
        charge_efficiency = 0.0000;
    }
	


    return charge_efficiency;
}


/* Exported functions ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : bms_soc_update
//  Description: 更新电池库仑积分、动态电压补偿及 SOC 校正
//  Param      : battery    - 电池运行数据，正电流为充电，负电流为放电
//               elapsed_ms - 距离上次有效更新的采样时间，单位 ms
//  Return     : true=更新成功，false=输入或运行状态无效
//  Others     : 检查电池实例、配置及实时采样有效性；
//               根据电流和采样间隔执行库仑积分；
//               根据参考 SOC 偏差动态调整充放电积分倍率；
//               统计静置及放空条件持续时间；
//               计算电流引起的端电压补偿和参考 SOC；
//               根据满充、放空及静置条件修正 SOC；
//               同步剩余容量及电压采样基准
//  Author     : Chen Liang 2026-10-16
*******************************************************************************/
bool bms_soc_update(bms_battery_t *battery, uint32_t elapsed_ms)
{
    const battery_config_t *config;
    battery_soc_t          *soc_info;

    double capacity_mah;
    double delta_mah;
    float  alpha;
    bool   voltage_stable;

    /*
     * 检查 SOC 更新条件：
     * 1. 电池对象与初始化时绑定的实例相同；
     * 2. 电池配置指针未发生变化；
     * 3. 采样时间位于允许范围；
     * 4. 电池电压和电流为有效有限数值。
     */
    if ((battery == NULL)
    ||  (battery != s_soc.owner)
    ||  (battery->configInfo != s_soc.config)
    ||  !bms_soc_config_valid(battery->configInfo)
    ||  (elapsed_ms == 0U)
    ||  (elapsed_ms > BMS_SOC_MAX_UPDATE_MS)
    ||  !(battery->voltage_v > 0.0f)
    ||  !(battery->voltage_v < FLT_MAX)
    ||  !(battery->current_ma > -FLT_MAX)
    ||  !(battery->current_ma < FLT_MAX))
    {
        /*
         * 本次数据无效时清除连续静置及放空计时，
         * 并使上一次采样电压失效。
         */
        s_soc.rest_ms          = 0U;
        s_soc.empty_ms         = 0U;
        s_soc.has_last_voltage = false;

        return false;
    }

    /* 获取当前电池配置及 SOC 运行数据。 */
    config       = battery->configInfo;
    soc_info     = &battery->soc_info;
    capacity_mah = config->design_capacity_mah;

    /*
     * 计算本次采样间隔对应的电量变化量。
     *
     * delta_mAh = |I(mA)| × dt(ms) / 3600000
     */
    delta_mah = (double)bms_soc_abs(battery->current_ma) * ((double)elapsed_ms / (double)BMS_SOC_MS_PER_HOUR);

    /*
     * 电流方向约定：
     *
     * current_ma > 0：电池充电；
     * current_ma < 0：电池放电；
     * current_ma = 0：无库仑积分增量。
     */
    if (battery->current_ma > 0.0f)
    {
        /*
         * 根据主 SOC 和补偿参考 SOC 的偏差，
         * 调整充电库仑积分倍率。
         */
        delta_mah *= bms_soc_charge_efficiency(config, soc_info, battery);

        /* 累加经过修正后的历史充电量。 */
        bms_soc_add_total(&soc_info->charge_mah_total,&s_soc.charge_fraction_mah,delta_mah);

        /* 将本次有效充电量加入内部剩余容量。 */
        s_soc.remaining_capacity_mah += delta_mah;
    }
    else if (battery->current_ma < 0.0f)
    {
        /*
         * 根据主 SOC 和补偿参考 SOC 的偏差，
         * 调整放电库仑积分倍率。
         */
        delta_mah *= bms_soc_discharge_efficiency(config, soc_info);

        /* 累加经过修正后的历史放电量。 */
        bms_soc_add_total(&soc_info->discharge_mah_total,&s_soc.discharge_fraction_mah,delta_mah);

        /* 从内部剩余容量中扣除本次有效放电量。 */
        s_soc.remaining_capacity_mah -= delta_mah;
    }

    /* 将内部剩余容量限制在 0～设计容量之间。 */
    if (s_soc.remaining_capacity_mah < 0.0)
    {
        s_soc.remaining_capacity_mah = 0.0;
    }
    else if (s_soc.remaining_capacity_mah > capacity_mah)
    {
        s_soc.remaining_capacity_mah = capacity_mah;
    }

    /*
     * 将剩余容量换算为主 SOC。
     *
     * SOC = remaining_capacity / design_capacity × 100
     */
    soc_info->soc = (float)(s_soc.remaining_capacity_mah * (double)BMS_SOC_PERCENT_FULL / capacity_mah);

    /*
     * 判断电池端电压变化速率是否满足静置要求。
     *
     * |Vnow - Vlast| <= dvdt_limit × dt
     *
     * 第一次有效采样只建立电压基准，
     * 不参与连续静置时间累计。
     */
    voltage_stable =
        s_soc.has_last_voltage &&
        (bms_soc_abs(battery->voltage_v - s_soc.last_voltage_v) <= config->rest_dvdt_v_per_s * (float)elapsed_ms / BMS_SOC_MS_PER_SECOND);

    /*
     * 静置条件：
     * 1. 已配置有效静置时间；
     * 2. 电池电流绝对值不超过静置阈值；
     * 3. 电池电压变化速率满足稳定条件。
     */
    if ((config->rest_time_ms > 0U)
    &&  (bms_soc_abs(battery->current_ma) <= config->rest_current_ma)
    &&   voltage_stable)
    {
        /* 连续满足静置条件时累计时间。 */
        s_soc.rest_ms = bms_soc_add_time(s_soc.rest_ms, elapsed_ms);
    }
    else
    {
        /* 静置条件不满足时重新开始累计。 */
        s_soc.rest_ms = 0U;
    }

    /*
     * 根据当前电池端电压计算原始 OCV 参考 SOC。
     *
     * 此处未进行负载电压补偿，
     * 带载时该结果可能偏离真实静置 SOC。
     */
    soc_info->static_soc = bms_soc_from_ocv(battery->voltage_v);

    /*
     * 检测电流变化，用于触发动态电压补偿系数计算。
     *
     * 当电流与保存基准的差值超过 20mA，
     * 且当前电流小于 100mA 时进入补偿等待状态。
     */
    if (bms_soc_abs(battery->current_ma - s_soc.last_curr) > 20 && battery->current_ma < 100)
    {
        s_soc.coeff_update   = true;
        s_soc.coeff_delay_ms = 0;
    }

    /*
     * 动态电压补偿系数计算：
     *
     * coeff = |Vlast - Vnow| / |Inow - Ilast|
     *
     * 当前实现以更新调用次数作为等待计数，
     * 不直接使用 elapsed_ms。
     */
    if (s_soc.coeff_update)
    {
        s_soc.coeff_delay_ms++;

        /* 等待计数达到 20 后更新电压补偿系数。 */
        if (s_soc.coeff_delay_ms >= 28)
        {
            s_soc.coeff_val    = bms_soc_abs(s_soc.last_voltage - battery->voltage_v) / bms_soc_abs(battery->current_ma - s_soc.last_curr);
            s_soc.coeff_val    = bms_soc_abs(s_soc.coeff_val);
			s_soc.coeff_update = false;
        }
    }
    else
    {
        /*
         * 未处于补偿计算等待阶段时，
         * 更新电流和电压基准。
         */
        s_soc.coeff_delay_ms = 0;
        s_soc.last_curr      = battery->current_ma;
        s_soc.last_voltage   = battery->voltage_v;
    }

    /*
     * 根据电池电流进行端电压补偿。
     *
     * Vocv_est = Vterminal - coeff × I
     *
     * 正电流为充电时，补偿后电压降低；
     * 负电流为放电时，补偿后电压升高。
     *
     * 已取得动态系数且不处于更新阶段时使用动态系数；
     * 否则使用固定补偿系数 0.000061 V/mA。
     */
    if (!(s_soc.coeff_val == 0 || s_soc.coeff_update))
    {
        s_soc.coeff_soc = bms_soc_from_ocv(battery->voltage_v - (s_soc.coeff_val * battery->current_ma));
    }
    else
    {
        s_soc.coeff_soc = bms_soc_from_ocv(battery->voltage_v - (0.000061f * battery->current_ma));
    }

    /*
     * 当补偿参考 SOC 与主 SOC 偏差超过 3 个百分点时，
     * 清除动态补偿系数。
     *
     * 后续计算将回退至固定补偿系数。
     */
    if (bms_soc_abs(s_soc.coeff_soc - soc_info->soc) > 3
	|| (s_soc.coeff_soc == 0 && battery->current_ma > 500))
    {
        s_soc.coeff_val = 0;
    }

    /*
     * 当充放电电流绝对值超过 150mA 时，
     * 使用补偿后的参考 SOC 更新 static_soc。
     */
    if (bms_soc_abs(battery->current_ma) > 150)
    {
        soc_info->static_soc = s_soc.coeff_soc;
    }

    /*
     * 放空端点检测：
     *
     * 1. 电池状态为 BAT_STATE_DISCHARGING；
     * 2. 当前电流大于配置的静置电流阈值；
     * 3. 电池端电压不高于放电截止电压。
     *
     * 以下判断保留原实现。
     */
    if ((battery->state == BAT_STATE_DISCHARGING)
    &&  (battery->current_ma > config->rest_current_ma)
    &&  (battery->voltage_v <= config->cutoff_voltage_v))
    {
        /* 连续满足放空条件时累计时间。 */
        s_soc.empty_ms = bms_soc_add_time(s_soc.empty_ms, elapsed_ms);
    }
    else
    {
        /* 任一条件不满足时重新累计放空时间。 */
        s_soc.empty_ms = 0U;
    }

    /*
     * 满充端点校正：
     * 需要充电状态机确认充满，
     * 且电池端电压达到配置的满充电压。
     */
    if ((battery->state == BAT_STATE_FULL)
    &&  (battery->voltage_v >= config->full_voltage_v)
	&&  (battery->current_ma < 500)
	&&  (soc_info->soc > 95.0))
    {
        /* 将主 SOC 和内部剩余容量同步为满充状态。 */
        soc_info->soc = BMS_SOC_PERCENT_FULL;
        s_soc.remaining_capacity_mah = capacity_mah;
    }

    /*
     * 放空端点校正：
     * 放空条件持续达到规定时间后，
     * 将主 SOC 及内部剩余容量设置为零。
     */
    else if (s_soc.empty_ms >= BMS_SOC_ENDPOINT_HOLD_MS)
    {
        soc_info->soc = 0.0f;
        s_soc.remaining_capacity_mah = 0.0;
    }

    /*
     * 静置 OCV 修正：
     *
     * 连续静置时间达到设定值后，
     * 使用一阶低通滤波逐步修正主 SOC。
     *
     * 当前实现仅在参考 SOC 小于主 SOC 时向下修正，
     * 不执行向上修正。
     */
    else if ((s_soc.rest_ms >= config->rest_time_ms) && (config->rest_time_ms > 0U))
    {
        /*
         * 一阶滤波系数：
         *
         * alpha = dt / (tau + dt)
         */
        alpha = (float)elapsed_ms / (BMS_SOC_OCV_CORRECTION_TAU_MS + (float)elapsed_ms);

        /*
         * 仅当 OCV 参考 SOC 低于主 SOC 时执行修正：
         *
         * SOCnew = SOCold + alpha × (SOCocv - SOCold)
         */
        if (soc_info->static_soc < soc_info->soc)
        {
            soc_info->soc += alpha * (soc_info->static_soc - soc_info->soc);
        }

        /* 将修正后的 SOC 限制在 0～100%。 */
        soc_info->soc = bms_soc_clamp(soc_info->soc, BMS_SOC_PERCENT_FULL);

        /*
         * 根据修正后的 SOC 反算内部剩余容量，
         * 保持 SOC 与剩余容量一致。
         */
        s_soc.remaining_capacity_mah = capacity_mah * ((double)soc_info->soc / (double)BMS_SOC_PERCENT_FULL);
    }

    /* 同步内部剩余容量到电池运行数据。 */
    soc_info->remaining_capacity_mah = (float)s_soc.remaining_capacity_mah;

    /* 保存本次电池电压，供下次计算电压变化速率。 */
    s_soc.last_voltage_v   = battery->voltage_v;
    s_soc.has_last_voltage = true;

    return true;
}


/*******************************************************************************
//  Function   : bms_soc_force_set
//  Description: 强制设置电池 SOC 并同步内部剩余容量
//  Param      : battery     - 已初始化的电池运行对象
//               soc_percent - 目标 SOC 百分比，范围 0～100
//  Return     : true=设置成功，false=参数或对象无效
//  Others     : 检查电池对象、配置及目标 SOC；
//               根据目标 SOC 重新计算剩余容量；
//               同步电池运行数据中的 SOC 与剩余容量；
//               清除静置、放空及小数电量累计状态；
//               不修改 SOH、循环次数及历史累计充放电量
//  Author     : Chen Liang 2026-12-01
*******************************************************************************/
bool bms_soc_force_set(bms_battery_t *battery, float soc_percent)
{
    /* 检查电池实例、配置及目标 SOC 范围。 */
    if ((battery == NULL)
    ||  (battery != s_soc.owner)
    ||  (battery->configInfo != s_soc.config)
    ||  !bms_soc_config_valid(battery->configInfo)
    ||  !(soc_percent >= 0.0f)
    ||  !(soc_percent <= BMS_SOC_PERCENT_FULL))
    {
        return false;
    }

    /*
     * 根据目标 SOC 计算内部剩余容量。
     *
     * remaining_capacity = design_capacity × SOC / 100
     */
    s_soc.remaining_capacity_mah =(double)battery->configInfo->design_capacity_mah * ((double)soc_percent / (double)BMS_SOC_PERCENT_FULL);

    /* 同步主 SOC 及剩余容量。 */
    battery->soc_info.soc = soc_percent;
    battery->soc_info.remaining_capacity_mah = (float)s_soc.remaining_capacity_mah;

    /* 清除静置及放空端点累计状态。 */
    s_soc.rest_ms  = 0U;
    s_soc.empty_ms = 0U;

    /* 清除历史电量计数中的 RAM 小数累计部分。 */
    s_soc.charge_fraction_mah    = 0.0;
    s_soc.discharge_fraction_mah = 0.0;

    /* 清除电压稳定性检测基准。 */
    s_soc.last_voltage_v   = 0.0f;
    s_soc.has_last_voltage = false;

    return true;
}
