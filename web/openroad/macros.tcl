# Where memories go, in the browser's OpenROAD, which has no macro placer (it needs OR-Tools): place_macro as the desktop's, and for a design that says nothing
# of them, rows from the core's lower left corner with the flow's halo between. ponytail: blind to what a memory talks to; give flow_run its `macros` for a
# better floorplan, or build on the desktop.
proc near_track { value tracks } {
  set best [lindex $tracks 0]
  foreach t $tracks { if { abs($t - $value) < abs($best - $value) } { set best $t } }
  return $best
}
# Its pins on the routing tracks of their layers: the first signal pin of each direction stands for all
proc snap_macro { inst } {
  set block [ord::get_db_block]
  foreach { direction get x y } { VERTICAL getGridX xMin xMax HORIZONTAL getGridY yMin yMax } {
    foreach pin [$inst getITerms] {
      set term [$pin getMTerm]
      if { [$term getSigType] in { POWER GROUND } } { continue }
      set box [lindex [[lindex [$term getMPins] 0] getGeometry] 0]
      set layer [$box getTechLayer]
      if { $layer eq "NULL" || [$layer getDirection] ne $direction } { continue }
      set grid [$block findTrackGrid $layer]
      if { $grid eq "NULL" } { continue }
      set r [$pin getBBox]
      set at [expr { ([$r $x] + [$r $y]) / 2 }]
      set by [expr { [near_track $at [$grid $get]] - $at }]
      lassign [$inst getLocation] lx ly
      if { $direction eq "VERTICAL" } { $inst setLocation [expr { $lx + $by }] $ly } else { $inst setLocation $lx [expr { $ly + $by }] }
      break
    }
  }
}
proc put_macro { inst x y orient } {
  $inst setOrient $orient
  $inst setLocation $x $y
  snap_macro $inst
  $inst setPlacementStatus FIRM
  lassign [$inst getLocation] lx ly
  set u [[ord::get_db_block] getDbUnitsPerMicron]
  puts "\[INFO\] [$inst getName] ([[$inst getMaster] getName]) at [expr { $lx / double($u) }] [expr { $ly / double($u) }] $orient"
}
proc place_macro { args } {
  array set a { -orientation R0 }
  foreach { k v } [lsearch -all -inline -not -glob $args {-exact}] { set a($k) $v }
  set block [ord::get_db_block]
  set inst [$block findInst $a(-macro_name)]
  if { $inst eq "NULL" } { error "place_macro: no instance $a(-macro_name)" }
  set u [$block getDbUnitsPerMicron]
  lassign $a(-location) x y
  put_macro $inst [expr { round($x * $u) }] [expr { round($y * $u) }] $a(-orientation)
}
# R180 for one whose pins are on the side away from the middle of the core: its wires would all have to go round it
proc facing_in { inst y core } {
  set height [[$inst getMaster] getHeight]; set sum 0; set pins 0
  foreach term [[$inst getMaster] getMTerms] {
    if { [$term getSigType] in { POWER GROUND } } { continue }
    set r [$term getBBox]
    incr sum [expr { [$r yMin] + [$r yMax] }]; incr pins
  }
  if { !$pins } { return R0 }
  set low [expr { $sum < $pins * $height }]
  return [expr { $low == ($y + $height / 2 < ([$core yMin] + [$core yMax]) / 2) ? "R180" : "R0" }]
}
proc rtl_macro_placer { args } {
  set block [ord::get_db_block]
  set u [$block getDbUnitsPerMicron]
  set core [$block getCoreArea]
  lassign [expr { [info exists ::env(MACRO_PLACE_HALO)] && $::env(MACRO_PLACE_HALO) ne "" ? $::env(MACRO_PLACE_HALO) : "10 10" }] hx hy
  if { $hy eq "" } { set hy $hx }
  set hx [expr { round($hx * $u) }]; set hy [expr { round($hy * $u) }]
  set x [expr { [$core xMin] + $hx }]; set y [expr { [$core yMin] + $hy }]; set tall 0
  foreach inst [$block getInsts] {
    if { ![[$inst getMaster] isBlock] || [$inst isFixed] } { continue }
    set w [[$inst getMaster] getWidth]; set h [[$inst getMaster] getHeight]
    if { $x + $w + $hx > [$core xMax] && $tall > 0 } { set x [expr { [$core xMin] + $hx }]; incr y [expr { $tall + $hy }]; set tall 0 }
    if { $x + $w > [$core xMax] || $y + $h > [$core yMax] } { error "the memories do not fit the core: let the cells fill less of it" }
    put_macro $inst $x $y [facing_in $inst $y $core]
    incr x [expr { $w + $hx }]; set tall [expr { max($tall, $h) }]
  }
}
