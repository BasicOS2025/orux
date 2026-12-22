/* SPDX-License-Identifier: GPL-2.0-only */
static unsigned month_days(unsigned year,unsigned month) {
    static const unsigned days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return days[month-1]+(month==2&&guest_leap_year(year));
}
static bool system_ms(const uint8_t *p,unsigned year,int64_t *ms) {
    unsigned month=le16(p+2),day=le16(p+6),hour=le16(p+8),min=le16(p+10),sec=le16(p+12),sub=le16(p+14);
    bool relative=year&&!le16(p);
    if (!relative) year=le16(p);
    if (year<1601||year>30827||!month||month>12||!day||hour>=24||min>=60||sec>=60||sub>=1000) return false;
    unsigned y=year-1;
    unsigned days=(year-1601)*365+y/4-y/100+y/400-388;
    for (unsigned i=1;i<month;i++) days+=month_days(year,i);
    if (relative) {
        unsigned dow=le16(p+4);
        if (dow>6||day>5) return false;
        day=1+(dow+7-(days+1)%7)%7+7*(day-1);
        if (day>month_days(year,month)) day-=7;
    }
    if (day>month_days(year,month)) return false;
    *ms=((int64_t)(days+day-1)*86400+hour*3600+min*60+sec)*1000+sub;
    return true;
}
static enum call_result timezone_call(struct vm *vm) {
    uint64_t a[3];
    for (unsigned i=0;i<3;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=12;
    const uint8_t *tz=a[0]?read_memory(vm,a[0],172):NULL,*in=read_memory(vm,a[1],16);
    uint8_t *out=memory(vm,a[2],16);
    if (!in||!out||(a[0]&&!tz)) return CALL_FAIL;
    int64_t ms;
    if (!system_ms(in,0,&ms)) goto invalid;
    if (tz) {
        ms-=(int64_t)(int32_t)le32(tz)*60000;
        if (le16(tz+70)||le16(tz+154)) {
            int64_t standard,daylight;
            if (!system_ms(tz+68,le16(in),&standard)||!system_ms(tz+152,le16(in),&daylight)) goto invalid;
            int64_t sb=(int64_t)(int32_t)le32(tz+84)*60000,db=(int64_t)(int32_t)le32(tz+168)*60000;
            standard+=db;
            daylight+=sb;
            bool dst=daylight<standard?(ms>=daylight&&ms<standard):(ms>=daylight||ms<standard);
            ms-=dst?db:sb;
        }
    }
    if (ms<0||ms>INT64_MAX/10000) goto invalid;
    write_system_time(out,ms*10000);
    vm->cpu.r[AX]=1;
    return CALL_CONTINUE;
invalid:
    vm->cpu.last_error=87;
    vm->cpu.r[AX]=0;
    return CALL_CONTINUE;
}
