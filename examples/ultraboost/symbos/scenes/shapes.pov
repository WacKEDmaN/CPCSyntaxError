// One of each shape
camera { location <1.5, 4, -9> look_at <0, 0.8, 0.5> angle 46 }
light_source { <-5, 9, -6> color rgb <1, 0.95, 0.85> area_light <0.8, 0, 0>, <0, 0, 0.8>, 4, 4 }
light_source { <8, 6, -8> color rgb 0.3 shadowless }
background { color rgb <0.35, 0.5, 0.75> }
#declare Shiny = finish { phong 0.9 phong_size 60 reflection 0.15 }
plane { y, 0 pigment { wood color rgb <0.75, 0.5, 0.25>, color rgb <0.5, 0.28, 0.1> scale 0.6 turbulence 0.25 rotate x*90 translate <-9, 2, 0> } finish { reflection 0.06 } }
box { <-0.8, 0, -0.8>, <0.8, 1.6, 0.8>
  pigment { marble color rgb <0.95, 0.95, 0.9>, color rgb <0.2, 0.35, 0.3> turbulence 0.9 scale 0.7 }
  finish { phong 0.5 reflection 0.08 } rotate y*35 translate <-2.9, 0, 1.4>
}
sphere { <-0.7, 0.9, -1.2>, 0.9 pigment { color rgb <0.95, 0.75, 0.2> } finish { Shiny } }
cylinder { <0, 0, 0>, <0, 1.9, 0>, 0.6 pigment { color rgb <0.2, 0.5, 0.9> } finish { Shiny } translate <0, 0, 2.2> }
cone { <0, 0, 0>, 0.9, <0, 2.1, 0>, 0 pigment { color rgb <0.2, 0.75, 0.3> } finish { Shiny } translate <2.6, 0, 1.6> }
torus { 0.8, 0.3 pigment { Red } finish { Shiny } rotate x*-55 translate <1.7, 0.95, -1.3> }
triangle { <-3.6, 0, 4>, <3.6, 0, 4>, <0, 4.4, 4.6> pigment { color rgb <0.6, 0.4, 0.7> } }
