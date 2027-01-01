// Three balls on a chequered floor
camera { location <0, 2.2, -7> look_at <0, 0.9, 0> angle 48 }
light_source { <-6, 9, -7> color White }
light_source { <7, 5, -3> color rgb 0.35 shadowless }
sky_sphere { pigment { gradient y color_map {
  [0 color rgb <0.75, 0.85, 1>] [1 color rgb <0.1, 0.25, 0.7>] } } }
plane { y, 0
  pigment { checker color rgb <0.9, 0.9, 0.85>, color rgb <0.15, 0.2, 0.35> }
  finish { reflection 0.12 }
}
sphere { <0, 1, 0.6>, 1
  pigment { color rgb <0.9, 0.9, 0.95> }
  finish { diffuse 0.2 reflection 0.7 phong 1 phong_size 80 }
}
sphere { <-1.9, 0.75, -0.4>, 0.75
  pigment { Red } finish { phong 0.8 reflection 0.1 }
}
sphere { <1.9, 0.75, -0.6>, 0.75
  pigment { color rgbt <0.8, 1, 0.9, 0.92> }
  finish { phong 1 phong_size 120 diffuse 0.1 }
  interior { ior 1.45 }
}
