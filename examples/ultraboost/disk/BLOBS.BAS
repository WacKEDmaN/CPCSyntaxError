10 ' BLOBS in machine code (cpc/asm/blobs.asm): loads BLOBS.BIN at &8000 and runs it
20 MEMORY &3FFF:A$="BLOBS.BIN":|MCRUN,@A$:|GFX,0:CLEAR:RUN"DISC"
