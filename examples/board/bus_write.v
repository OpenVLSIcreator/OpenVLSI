// A write over a bus
// Button 0 asks for a write of four words. Each step waits until the other side is ready, which is switch 0: put it off and the write stands still. Lights, from the right: address given, word given, last word, done.
module board(input clk, input rst, input [3:0] sw, input [3:0] btn, output [3:0] led, output [15:0] hex);
  localparam IDLE = 0, ADDRESS = 1, DATA = 2, RESPONSE = 3;
  reg [1:0] state;
  reg [1:0] word;
  reg [7:0] writes;
  wire ready = sw[0];
  always @(posedge clk)
    if (rst) begin state <= IDLE; word <= 0; writes <= 0; end
    else case (state)
      IDLE:     if (btn[0]) state <= ADDRESS;
      ADDRESS:  if (ready) begin state <= DATA; word <= 0; end
      DATA:     if (ready) begin word <= word + 1; if (word == 3) state <= RESPONSE; end
      RESPONSE: if (ready) begin writes <= writes + 1; state <= IDLE; end
    endcase
  assign led = {state == RESPONSE, state == DATA && word == 3, state == DATA, state == ADDRESS};
  assign hex = {2'b0, state, 2'b0, word, writes};
endmodule
