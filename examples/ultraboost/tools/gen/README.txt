Generators for the test disc's data (run from anywhere; each takes this folder as its argument).

BOING (the ball model, 50 vertices, 60 faces):
  python -I gen_boing.py <this folder>        boing_body.bas + sphere.json -> ../../disk/BOING.BAS
  (the machine code's copy is in ../../asm/boing.asm: regenerate sphere_v.inc / sphere_f.inc
   from sphere.json and paste if the ball changes)

DARK BASE (the level, the wall paint lists, the art):
  python -I ../make_darkbase.py               -> ../../asm/darkbase_data.inc, ../../asm/dbart_stream.bin
                                                 (and darkbase_art.png here, to look at)
Then python -I ../../make_disk.py.
