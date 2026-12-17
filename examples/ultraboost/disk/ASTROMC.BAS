10 ' ASTRO in machine code (cpc/asm/astro.asm): loads ASTROMC.BIN at &8000 and runs it
20 MEMORY &3FFF:A$="ASTROMC.BIN":|MCRUN,@A$:|GFX,0:CLEAR:RUN"DISC"
