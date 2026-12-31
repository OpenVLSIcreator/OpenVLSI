# A routed layout (DEF) and the shapes of its cells as one GDS: what OpenROAD-flow-scripts' util/def2stream.py does, in the Ruby that the browser's KLayout has.
# From -rd: tech_file, layer_map, in_def, design_name, in_files, allow_empty, out_file
wrong = 0
tech = RBA::Technology.new
tech.load($tech_file)
options = tech.load_layout_options
options.lefdef_config.map_file = $layer_map unless $layer_map.to_s.empty?
main = RBA::Layout.new
main.read($in_def, options)
# The cells as their LEF outlines go; the vias that KLayout makes of the LEFs', and fill, stay
top_index = main.cell($design_name).cell_index
main.each_cell { |c| c.clear unless c.cell_index == top_index || c.name.start_with?("VIA_") || c.name.end_with?("_DEF_FILL") }
$in_files.split.each do |f|
  puts "\t#{f}"
  main.read(f)
end
only = RBA::Layout.new
only.dbu = main.dbu
only.create_cell($design_name).copy_tree(main.cell($design_name))
may_be_empty = $allow_empty.to_s.empty? ? nil : Regexp.new("\\A(?:#{$allow_empty})")
only.each_cell do |c|
  next unless c.is_empty?
  if may_be_empty&.match?(c.name)
    puts "[WARNING] LEF Cell '#{c.name}' ignored. Matches GDS_ALLOW_EMPTY."
  else
    puts "[ERROR] LEF Cell '#{c.name}' has no matching GDS/OAS cell. Cell will be empty."
    wrong += 1
  end
end
only.each_cell do |c|
  next if c.name == $design_name || c.parent_cells > 0
  puts "[ERROR] Found orphan cell '#{c.name}'"
  wrong += 1
end
only.write($out_file)
puts "[INFO] All LEF cells have matching GDS/OAS cells" if wrong == 0
exit(wrong) if wrong > 0
