10 ' QIXMC in machine code (cpc/asm/qix.asm): loads QIXMC.BIN at &8000 and runs it
20 MEMORY &3FFF:A$="QIXMC.BIN":|MCRUN,@A$:|GFX,0:CLEAR:RUN"DISC"
