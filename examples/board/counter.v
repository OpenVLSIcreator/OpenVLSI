// A counter
// Every clock edge it adds what the switches say, in binary. Buttons and switches together make the lights.
module board(input clk, input rst, input [3:0] sw, input [3:0] btn, output [3:0] led, output [15:0] hex);
  reg [15:0] count;
  always @(posedge clk) if (rst) count <= 0; else count <= count + sw;
  assign hex = count, led = sw ^ btn;
endmodule
