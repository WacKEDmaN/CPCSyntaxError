10 ' SOLID in machine code (cpc/asm/solid.asm): loads SOLIDMC.BIN at &8000 and runs it
20 MEMORY &3FFF:A$="SOLIDMC.BIN":|MCRUN,@A$:|GFX,0:CLEAR:RUN"DISC"
