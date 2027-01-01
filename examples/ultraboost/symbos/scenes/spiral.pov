// A loop places the balls: change 20, or the colours
camera { location <0, 5, -8.5> look_at <0, 1.3, 0> angle 44 }
light_source { <-6, 10, -6> color White }
light_source { <6, 4, -8> color rgb <0.3, 0.3, 0.4> shadowless }
background { color rgb <0.03, 0.03, 0.08> }
plane { y, 0 pigment { color rgb <0.1, 0.12, 0.2> } finish { reflection 0.35 } }
#for (N, 0, 20)
  #declare A = N * 0.75 + clock * 2 * pi;
  sphere { <cos(A) * (3 - N * 0.12), 0.3 + N * 0.16, sin(A) * (3 - N * 0.12)>, 0.42 - N * 0.012
    pigment { color rgb <0.5 + 0.5 * sin(N * 0.5), 0.5 + 0.5 * sin(N * 0.5 + 2), 0.5 + 0.5 * sin(N * 0.5 + 4)> }
    finish { phong 1 phong_size 70 reflection 0.2 }
  }
#end
