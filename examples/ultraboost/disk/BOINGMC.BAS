10 ' BOING in machine code (cpc/asm/boing.asm): loads BOINGMC.BIN at &8000 and runs it
20 MEMORY &3FFF:A$="BOINGMC.BIN":|MCRUN,@A$:|GFX,0:CLEAR:RUN"DISC"
