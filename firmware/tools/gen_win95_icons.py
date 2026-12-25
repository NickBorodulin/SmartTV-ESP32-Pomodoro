from PIL import Image
from pathlib import Path
root=Path(r'E:\Install\ESP\Pomoodoro')
srcdir=root/'firmware'/'icons'/'win95'
out=root/'firmware'/'main'/'win95_icons.h'
items=[('CLOCK','time-date'),('FOCUS','run'),('MINI','programs'),('WEATHER','entire-network'),('SETTINGS','settings'),('LOGO','windows-logo')]
lines=['/* Windows 95 icons for the device screen carousel (approved set).',
       ' * Source PNGs: firmware/icons/win95/. 4bpp, first nibble = left pixel,',
       ' * index 0 = transparent; palette values are RGB565. */',
       '#pragma once','#include <stdint.h>','',
       'typedef struct { uint8_t w, h, pal_count; const uint16_t *pal; const uint8_t *px; } win95_icon_t;','']
for name,fn in items:
    im=Image.open(srcdir/(fn+'.png')).convert('RGBA')
    assert im.size==(32,32), (fn,im.size)
    pal=[]; pi={}; idx=[]
    for r,g,b,a in im.get_flattened_data() if hasattr(im,'get_flattened_data') else im.getdata():
        if a<128:
            idx.append(0)
        else:
            c=((r>>3)<<11)|((g>>2)<<5)|(b>>3)
            if c not in pi:
                assert len(pal)<15,(fn,'too many colors')
                pi[c]=len(pal)+1; pal.append(c)
            idx.append(pi[c])
    assert len(idx)==1024
    packed=[(idx[i]<<4)|idx[i+1] for i in range(0,1024,2)]
    lines.append(f'static const uint16_t WIN95_{name}_PAL[{len(pal)}] = {{'+','.join(f'0x{x:04X}' for x in pal)+'};')
    for off in range(0,len(packed),24):
        lines.append(f'static const uint8_t WIN95_{name}_PX_{off//24}[{min(24,len(packed)-off)}] = {{'+','.join(f'0x{x:02X}' for x in packed[off:off+24])+'};')
    # contiguous combined array via including separate chunks? simpler single array
    # regenerate single array (drop chunks just emitted)
    lines=lines[:-( (len(packed)+23)//24 )]
    lines.append(f'static const uint8_t WIN95_{name}_PX[{len(packed)}] = {{'+','.join(f'0x{x:02X}' for x in packed)+'};')
    lines.append(f'static const win95_icon_t WIN95_{name} = {{32,32,{len(pal)},WIN95_{name}_PAL,WIN95_{name}_PX}};')
    lines.append('')
lines.append('static const win95_icon_t *const WIN95_SCREEN_ICONS[5] = {')
lines.append('    &WIN95_CLOCK, &WIN95_FOCUS, &WIN95_MINI, &WIN95_WEATHER, &WIN95_SETTINGS')
lines.append('};')
out.write_text('\n'.join(lines)+'\n',encoding='utf-8',newline='\n')
print('wrote',out,out.stat().st_size)
