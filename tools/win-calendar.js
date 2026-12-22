// SPDX-License-Identifier: GPL-2.0-only
// node tools/win-calendar.js > src/compat/win_calendar_data.h
const locales = ['tr-TR','en-US','de-DE','es-ES','fr-FR','it-IT','pt-BR',
                 'nl-NL','pl-PL','ro-RO','ru-RU','uk-UA','el-GR'];
const literal = value => 'u'+JSON.stringify(value);
console.log('// Generated from ICU via tools/win-calendar.js');
for (const locale of locales) {
    const format = options => new Intl.DateTimeFormat(locale,{timeZone:'UTC',...options});
    const names = (key,width,count) => {
        const f = format({[key]:width});
        return '{'+Array.from({length:count},(_,i)=>literal(f.format(
            key==='month'?Date.UTC(2023,i,1):Date.UTC(2023,0,1+i)))).join(',')+'}';
    };
    const number = new Intl.NumberFormat(locale).formatToParts(12345.6);
    const separator = type => literal(number.find(part=>part.type===type).value);
    const date = format({year:'numeric',month:'2-digit',day:'2-digit'}).formatToParts(Date.UTC(2023,0,1));
    const pattern = date.map(p=>({year:'yyyy',month:'MM',day:'dd'}[p.type]||p.value)).join('');
    const longDate = format({weekday:'long',day:'numeric',month:'long',year:'numeric'}).formatToParts(Date.UTC(2023,0,1));
    const longPattern = longDate.map(p=>({weekday:'dddd',day:'d',month:'MMMM',year:'yyyy'}[p.type]||
        (/\p{L}/u.test(p.value)?"'"+p.value+"'":p.value))).join('');
    const clock = format({hour:'numeric'}).resolvedOptions().hour12;
    const period = h=>literal(format({hour:'numeric',hour12:true}).formatToParts(Date.UTC(2023,0,1,h)).find(p=>p.type==='dayPeriod')?.value||'');
    console.log('{"'+locale+'",'+[literal(locale),literal(locale.slice(0,2)),literal(locale.slice(3)),separator('decimal'),separator('group'),
        literal(pattern),literal(longPattern),literal(clock?'h:mm:ss tt':'HH:mm:ss'),period(1),period(13),
        names('month','long',12),names('month','short',12),names('weekday','long',7),names('weekday','short',7)].join(',')+'},');
}
