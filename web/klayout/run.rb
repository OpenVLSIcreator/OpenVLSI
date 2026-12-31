# What a deck finds in KLayout's window and not here: the application itself, which IHP's asks for its version. Then the deck, $deck
module RBA
  class Application
    def self.instance = @instance ||= new
    def version = "KLayout #{RBA::VERSION rescue '0.30.12'}"
    def is_editable? = false
    def main_window = nil
    def process_events(*) = nil
  end
end
module Kernel
  # No other program runs here. IHP's LVS deck asks one (pmap) how much memory it has, for its log, and takes a part of the line it gets: a blank one
  def `(command) = command.start_with?("pmap ") ? " " * 80 : raise(Errno::ENOENT, command)
end
RBA::Macro::new($deck).run
