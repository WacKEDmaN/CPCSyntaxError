10 ' ASTRO in machine code (cpc/asm/astro.asm): loads ASTROMC.BIN at &8000 and runs it
20 MEMORY &3FFF:LOAD"ASTROMC.BIN",&8000:CALL &8000:|GFX,0:CLEAR:RUN"DISC"
