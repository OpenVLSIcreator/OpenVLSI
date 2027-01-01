# Fills a chip with IHP's own macros, as IHP's filler.py does, which needs KLayout's window and Python: klayout -b -r fill.rb -rd in=... -rd out=... -rd top=... -rd run=<the folder with macros/>
# -rd deep=1 goes through the cells once each instead of everywhere they are: a tenth of the memory (0.7 GB for a 1.76 mm chip), and about one piece of fill in 300 less
# Each macro is a DRC script that fills the layout on the screen. Here it reads the file and puts what it places into one of its own; out gets the three together
out = RBA::Layout::new
%w(ActGatP Metal TopMetal).each do |area|
  part = "#{$out}.#{area}.gds"
  macro = RBA::Macro::new("#{$run}/macros/sg13g2_filler_#{area}.lym")
  macro.text = "source(#{$in.inspect}, #{$top.inspect})\ntarget(#{part.inspect}, #{$top.inspect})\n#{$deep ? "deep\n" : ""}#{macro.text}"
  puts "Filling #{area}"
  macro.run
  out.read(part)
  File.delete(part)
end
out.write($out)
