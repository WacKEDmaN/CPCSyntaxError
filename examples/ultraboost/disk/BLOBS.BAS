10 ' BLOBS in machine code (cpc/asm/blobs.asm): loads BLOBS.BIN at &8000 and runs it
20 MEMORY &3FFF:LOAD"BLOBS.BIN",&8000:CALL &8000:|GFX,0:CLEAR:RUN"DISC"
