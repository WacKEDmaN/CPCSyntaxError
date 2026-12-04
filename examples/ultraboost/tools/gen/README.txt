Generators for the test disc's data (run from anywhere; each takes this folder as its argument).

BOING (the ball model, 50 vertices, 60 faces):
  python -I gen_boing.py <this folder>        boing_body.bas + sphere.json -> ../../disk/BOING.BAS
  (the machine code's copy is in ../../asm/boing.asm: regenerate sphere_v.inc / sphere_f.inc
   from sphere.json and paste if the ball changes)

ULTRA RACER (the meshes, the track, the map):
  python -I gen_racer.py <this folder>        -> racer.json (models, 400 segments, map points)
  python -I gen_racer_dat.py <this folder>    -> racer_stream.bin (the models as card commands)
  python -I gen_racer_inc.py <this folder>    -> ../../asm/racer_data.inc
Then python -I ../../make_disk.py.
