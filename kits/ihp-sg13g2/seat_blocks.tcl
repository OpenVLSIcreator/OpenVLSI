# The rows around a block or memory end on ground rails above and below it: IHP's NW.d reports one that ends on a supply rail. Each is moved by up to a
# row's height either way, on the routing tracks; the gap the rows keep from them all, 2 um at least, is widened until every one has a place.
set block [ord::get_db_block]
set dbu [$block getDbUnitsPerMicron]
set row [lindex [$block getRows] 0]
set height [[$row getSite] getHeight]
set base [[$row getBBox] yMin]
set ground [expr {[$row getOrient] eq "R0" ? 0 : 1}]
set step [expr {round(0.42 * $dbu)}]
for {set wider 0} {$wider < 10} {incr wider} {
  set halo [expr {2 * $dbu + $wider * $step}]
  set moves {}
  foreach inst [$block getInsts] {
    if { ![$inst isBlock] } { continue }
    set box [$inst getBBox]
    set y [$box yMin]
    set tall [expr {[$box yMax] - $y}]
    for {set k 0} {$k < 20} {incr k} {
      set dy [expr {($k % 2 ? 1 : -1) * (($k + 1) / 2) * $step}]
      set below [expr {int(floor(double($y + $dy - $halo - $base) / $height))}]
      set above [expr {int(ceil(double($y + $dy + $tall + $halo - $base) / $height))}]
      if { abs($below) % 2 == $ground && abs($above) % 2 == $ground } { break }
    }
    if { $k == 20 } { break }
    lappend moves $inst $dy
  }
  if { ![info exists k] || $k < 20 } { break }
}
if { [info exists k] && $k == 20 } { error "The rows around [$inst getName] cannot be made to end on ground rails" }
foreach {inst dy} $moves {
  lassign [$inst getLocation] x y
  set was [$inst getPlacementStatus]
  $inst setPlacementStatus PLACED
  $inst setLocation $x [expr {$y + $dy}]
  $inst setPlacementStatus $was
  puts "seated [$inst getName]: moved [expr {double($dy) / $dbu}] um, rows [expr {double($halo) / $dbu}] um away"
}
cut_rows -halo_width_x 2 -halo_width_y [expr {double($halo) / $dbu}]
