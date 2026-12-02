/* SPDX-License-Identifier: GPL-2.0-only */
#include "hi6526-path-plan.h"
#include "hi6526-path-native.h"
#include "charge-access.h"
#define P(n) BKY_PATH_##n
#define N(a) (sizeof(a)/sizeof((a)[0]))
static int add(struct bky_path_plan *p,uint16_t reg,uint8_t mask,uint8_t shift,uint8_t value)
{
    if(p->count>=BKY_PATH_MAX_STEPS || !mask || shift>7 || (((unsigned)value<<shift)&~(unsigned)mask))return 0;
    p->step[p->count++]=(struct bky_path_step){.field={reg,mask,shift,value},.kind=BKY_PATH_FIELD};return 1;
}
static int pause_us(struct bky_path_plan *p,uint32_t us)
{
    if(!us)return 1;
    if(p->count>=BKY_PATH_MAX_STEPS)return 0;
    p->step[p->count++]=(struct bky_path_step){.kind=BKY_PATH_DELAY,.delay_us=us};return 1;
}
static int kick(struct bky_path_plan *p)
{
    if(p->count>=BKY_PATH_MAX_STEPS)return 0;
    p->step[p->count++]=(struct bky_path_step){.kind=BKY_PATH_KICK,
        .field={P(V510_WATCHDOG_SOFT_RST_REG),P(WD_RST_N_MSK),P(WATCHDOG_TIMER_SHIFT),P(WATCHDOG_TIMER_RST)}};
    return 1;
}
static int table(struct bky_path_plan *p,const struct bky_charge_native_row *r,size_t n)
{
    for(size_t i=0;i<n;i++)if(!pause_us(p,(uint32_t)r[i].before_ms*1000) ||
       !add(p,r[i].reg,r[i].mask,r[i].shift,r[i].value) || !pause_us(p,(uint32_t)r[i].after_ms*1000))return 0;
    return 1;
}
#define TABLE(p,n) table(p,BkyPath_##n,N(BkyPath_##n))
static int mode_bits(struct bky_path_plan *p,enum bky_main_mode mode,int enable)
{
    if(mode==BKY_MAIN_LVC)return
        add(p,P(LVC_CHG_MODE_FLAG_REG),P(LVC_CHG_MODE_FLAG_MASK),P(LVC_CHG_MODE_FLAG_SHIFT),(uint8_t)enable) &&
        add(p,P(LVC_CHG_MODE_REG),P(LVC_CHG_MODE_MASK),P(LVC_CHG_MODE_SHIFT),(uint8_t)enable) &&
        add(p,P(LVC_CHG_EN_REG),P(LVC_CHG_EN_MASK),P(LVC_CHG_EN_SHIFT),(uint8_t)enable);
    return add(p,P(SC_CHG_MODE_FLAG_REG),P(SC_CHG_MODE_FLAG_MASK),P(SC_CHG_MODE_FLAG_SHIFT),(uint8_t)enable) &&
        add(p,P(SC_CHG_MODE_REG),P(SC_CHG_MODE_MASK),P(SC_CHG_MODE_SHIFT),(uint8_t)enable) &&
        add(p,P(SC_CHG_EN_REG),P(SC_CHG_EN_MASK),P(SC_CHG_EN_SHIFT),(uint8_t)enable);
}
static int stop(struct bky_path_plan *p)
{
    /* Stop power switches FIRST, then their mode/diagnostic flags; attempt
     * every item even after an error in the dedicated shutdown executor. */
    return add(p,P(CHG_ENABLE_REG),P(CHG_EN_MSK),P(CHG_EN_SHIFT),0) &&
        add(p,P(LVC_CHG_EN_REG),P(LVC_CHG_EN_MASK),P(LVC_CHG_EN_SHIFT),0) &&
        add(p,P(SC_CHG_EN_REG),P(SC_CHG_EN_MASK),P(SC_CHG_EN_SHIFT),0) &&
        add(p,P(LVC_CHG_MODE_REG),P(LVC_CHG_MODE_MASK),P(LVC_CHG_MODE_SHIFT),0) &&
        add(p,P(SC_CHG_MODE_REG),P(SC_CHG_MODE_MASK),P(SC_CHG_MODE_SHIFT),0) &&
        add(p,P(LVC_CHG_MODE_FLAG_REG),P(LVC_CHG_MODE_FLAG_MASK),P(LVC_CHG_MODE_FLAG_SHIFT),0) &&
        add(p,P(SC_CHG_MODE_FLAG_REG),P(SC_CHG_MODE_FLAG_MASK),P(SC_CHG_MODE_FLAG_SHIFT),0);
}
static int vbus(struct bky_path_plan *p,unsigned code)
{
    return add(p,P(CHG_OVP_VOLTAGE_REG),P(CHG_BUCK_OVP_VOLTAGE_MSK),P(CHG_BUCK_OVP_VOLTAGE_SHIFT),(uint8_t)code) &&
        add(p,P(CHG_UVP_VOLTAGE_REG),P(CHG_BUCK_UVP_VOLTAGE_MSK),P(CHG_BUCK_UVP_VOLTAGE_SHIFT),0) &&
        add(p,P(CHG_VBUS_VSET_REG),P(VBUS_VSET_MSK),P(VBUS_VSET_SHIFT),(uint8_t)code);
}
static int watchdog(struct bky_path_plan *p)
{return kick(p) && add(p,P(V510_WATCHDOG_CTRL_REG),P(WATCHDOG_TIMER_MSK),P(WATCHDOG_TIMER_SHIFT),6);}
int bky_main_path_plan(enum bky_path_recipe recipe,enum bky_main_mode mode,
    const struct bky_main_board *b,uint32_t battery_mv,struct bky_path_plan *out)
{
    if(!b || !out || b->sense_uohm!=1000 || b->lvc_ibus_ma<800 || b->lvc_ibus_ma>5600 ||
       b->sc_ibus_ma<800 || b->sc_ibus_ma>5600 || b->lvc_drop>1 || b->sc_drop>1 ||
       (b->sc_vbat_ovp_mv && (b->sc_vbat_ovp_mv<4000 || b->sc_vbat_ovp_mv>5270)) ||
       (mode!=BKY_MAIN_LVC && mode!=BKY_MAIN_SC))return 0;
    struct bky_path_plan p={0};int ok=0;
    switch(recipe) {
    case BKY_PATH_PREPARE:
        ok=stop(&p) &&
            add(&p,P(CHG_ANTI_REVERBST_REG),P(CHG_ANTI_REVERBST_RESET_MASK),P(CHG_ANTI_REVERBST_RESET_SHIFT),1) &&
            add(&p,P(CHG_ANTI_REVERBST_REG),P(CHG_ANTI_REVERBST_RESET_MASK),P(CHG_ANTI_REVERBST_RESET_SHIFT),0) &&
            add(&p,P(CHG_BUCK_MODE_CFG),P(CHG_BUCK_MODE_CFG_MASK),P(CHG_BUCK_MODE_CFG_SHIFT),0) &&
            add(&p,P(CHG_HIZ_CTRL_REG),P(CHG_HIZ_ENABLE_MSK),P(CHG_HIZ_ENABLE_SHIFT),1) && vbus(&p,2) &&
            add(&p,P(CHG_FASTCHG_TIMER_REG),P(CHG_FASTCHG_TIMER_MSK),P(CHG_FASTCHG_TIMER_SHIFT),1) && watchdog(&p) &&
            add(&p,P(BATFET_CTRL_CFG_REG),P(BATFET_CTRL_CFG_MSK),P(BATFET_CTRL_CFG_SHIFT),1) &&
            add(&p,P(CHG_OTG_REG0),P(CHG_OTG_LIM_MSK),P(CHG_OTG_LIM_SHIFT),1) &&
            add(&p,P(CHG_OTG_SWITCH_CFG_REG),P(CHG_OTG_SWITCH_MASK),P(CHG_OTG_SWITCH_SHIFT),0) &&
            add(&p,P(CHG_OTG_CFG_REG),P(CHG_OTG_EN_MSK),P(CHG_OTG_EN_SHIFT),0) && pause_us(&p,50000) &&
            add(&p,P(CHG_OTG_CFG_REG_0),P(CHG_OTG_MODE_MSK),P(CHG_OTG_MODE_SHIFT),0) &&
            TABLE(&p,v510_buck_common_opt_regs) && TABLE(&p,v510_buck_5v_extra_opt_regs);
        break;
    case BKY_PATH_CONFIGURE: {
        ok=mode==BKY_MAIN_LVC?(TABLE(&p,g_v510_lvc_opt_regs) && TABLE(&p,g_v510_lvc_extra_opt_regs_1moh)):
                              TABLE(&p,g_v510_sc_opt_regs);
        if(ok && mode==BKY_MAIN_SC && b->sc_vbat_ovp_mv)
            ok=add(&p,P(V510_CHG_DET_TOP_CFG_REG),P(V510_CHG_DET_TOP_CFG_MASK),P(V510_CHG_DET_TOP_CFG_SHIFT),
                   (uint8_t)((b->sc_vbat_ovp_mv-P(V510_CHG_DET_TOP_CFG_BASE))/P(V510_CHG_DET_TOP_CFG_STEP)));
        unsigned ma=mode==BKY_MAIN_LVC?b->lvc_ibus_ma:b->sc_ibus_ma;
        ok=ok && add(&p,P(DC_REGULATOR_IBUS_REG),P(DC_REGULATOR_IBUS_MASK),P(DC_REGULATOR_IBUS_SHIFT),
                    (uint8_t)((ma-P(DC_REGULATOR_IBUS_MIN))/P(DC_REGULATOR_IBUS_SETP))) &&
            add(&p,P(DC_VUSB2VBUS_DRPO_REG),P(DC_VUSB2VBUS_DRPO_MASK),P(DC_VUSB2VBUS_DRPO_SHIFT),
                mode==BKY_MAIN_LVC?b->lvc_drop:b->sc_drop);
        /* IBAT/VBAT/VOUT regulator functions explicitly no-op on V510.
         * Do not write the older V100/V200 registers for those DT values. */
        break;
    }
    case BKY_PATH_ENABLE:ok=mode_bits(&p,mode,1);break;
    case BKY_PATH_AFTER_ENABLE:ok=mode==BKY_MAIN_LVC?TABLE(&p,g_lvc_opt_regs_after_enabled):TABLE(&p,g_v510_sc_opt_regs_after_enabled);break;
    case BKY_PATH_STOP:ok=stop(&p);break;
    case BKY_PATH_RECOVER_BUCK: {
        struct bky_hi6526_field input,charge,term;struct bky_hi6526_input_context ctx={5000,0,0,0};
        if(battery_mv<3000 || battery_mv>4600 || !bky_hi6526_v510_input(475,&ctx,&input) ||
           !bky_hi6526_v510_charge(500,battery_mv,0,0,&charge) || !bky_hi6526_v510_termination(150,&term))return 0;
        ok=stop(&p) &&
            add(&p,P(CHG_ANTI_REVERBST_REG),P(CHG_ANTI_REVERBST_EN_MSK),P(CHG_ANTI_REVERBST_EN_SHIFT),0) &&
            add(&p,P(CHG_BUCK_MODE_CFG),P(CHG_BUCK_MODE_CFG_MASK),P(CHG_BUCK_MODE_CFG_SHIFT),1) &&
            add(&p,P(CHG_HIZ_CTRL_REG),P(CHG_HIZ_ENABLE_MSK),P(CHG_HIZ_ENABLE_SHIFT),0) &&
            TABLE(&p,v510_buck_common_opt_regs) && TABLE(&p,v510_buck_5v_extra_opt_regs) && vbus(&p,0) &&
            add(&p,P(CHG_FASTCHG_TIMER_REG),P(CHG_FASTCHG_TIMER_MSK),P(CHG_FASTCHG_TIMER_SHIFT),3) &&
            add(&p,0x2d6,1,0,1) && add(&p,0x2d7,0xf0,4,6) && /* SOC DPM_AUTO bit0, native mask typo bit4. */
            add(&p,P(CHG_EN_TERM_REG),P(CHG_EN_TERM_MSK),P(CHG_EN_TERM_SHIFT),0) &&
            add(&p,input.reg,input.mask,input.shift,input.value) && add(&p,charge.reg,charge.mask,charge.shift,charge.value) &&
            add(&p,term.reg,term.mask,term.shift,term.value) && watchdog(&p);
        /* Normal charging remains OFF; the independent normal-charge
         * supervisor must set its full policy before ever enabling it. */
        break;
    }
    default:return 0;
    }
    if(!ok)return 0;
    *out=p;return 1;
}
uint8_t bky_main_path_write_mask(uint16_t reg)
{
    uint8_t mask=bky_charge_write_mask(reg);
    const uint16_t regs[]={P(CHG_ANTI_REVERBST_REG),P(CHG_BUCK_MODE_CFG),P(CHG_HIZ_CTRL_REG),P(BATFET_CTRL_CFG_REG),
        P(CHG_OTG_REG0),P(CHG_OTG_SWITCH_CFG_REG),P(CHG_OTG_CFG_REG),P(CHG_OTG_CFG_REG_0),
        P(SC_CHG_MODE_FLAG_REG),P(SC_CHG_MODE_REG),P(SC_CHG_EN_REG),P(LVC_CHG_MODE_REG),P(LVC_CHG_EN_REG),
        P(DC_REGULATOR_IBUS_REG),P(DC_VUSB2VBUS_DRPO_REG),P(V510_CHG_DET_TOP_CFG_REG),P(CHG_EN_TERM_REG)};
    const uint8_t masks[]={P(CHG_ANTI_REVERBST_RESET_MASK)|P(CHG_ANTI_REVERBST_EN_MSK),P(CHG_BUCK_MODE_CFG_MASK),P(CHG_HIZ_ENABLE_MSK),P(BATFET_CTRL_CFG_MSK),
        P(CHG_OTG_LIM_MSK),P(CHG_OTG_SWITCH_MASK),P(CHG_OTG_EN_MSK),P(CHG_OTG_MODE_MSK),
        P(SC_CHG_MODE_FLAG_MASK)|P(LVC_CHG_MODE_FLAG_MASK),P(SC_CHG_MODE_MASK),P(SC_CHG_EN_MASK),P(LVC_CHG_MODE_MASK),P(LVC_CHG_EN_MASK),
        P(DC_REGULATOR_IBUS_MASK),P(DC_VUSB2VBUS_DRPO_MASK),P(V510_CHG_DET_TOP_CFG_MASK),P(CHG_EN_TERM_MSK)};
    for(size_t i=0;i<N(regs);i++)if(reg==regs[i])mask|=masks[i];
    const struct {const struct bky_charge_native_row *row;size_t count;} tables[]={
#define T(n) {BkyPath_##n,N(BkyPath_##n)}
        T(v510_buck_common_opt_regs),T(v510_buck_5v_extra_opt_regs),T(g_v510_lvc_opt_regs),
        T(g_v510_lvc_extra_opt_regs_1moh),T(g_v510_sc_opt_regs),T(g_v510_sc_opt_regs_after_enabled),T(g_lvc_opt_regs_after_enabled)};
#undef T
    for(size_t i=0;i<N(tables);i++)for(size_t j=0;j<tables[i].count;j++)if(reg==tables[i].row[j].reg)mask|=tables[i].row[j].mask;
    return mask;
}
int bky_main_path_read_allowed(uint16_t reg)
{return bky_main_path_write_mask(reg) || reg==0x2c9 || reg==0x2ca || reg==0x2cb || reg==0x2cc || reg==0x2cd || reg==0x2ce;}
int bky_hi6526_i2c_path_plan(uint16_t reg,int write,uint8_t value,struct bky_hi6526_i2c_plan *out)
{
    if(!out || (write!=0 && write!=1) || !(write?!!bky_main_path_write_mask(reg):bky_main_path_read_allowed(reg)))return 0;
    struct bky_hi6526_i2c_plan p={.slave=0x6b,.read_commands=2,.receive_bytes=(uint8_t)!write};
    p.page_select[0]=0x7f;p.page_select[1]=(uint16_t)((reg>>8)|0x200);
    p.read[0]=reg&255U;p.read[1]=write?(uint16_t)(value|0x200U):0x700;
    *out=p;return 1;
}
