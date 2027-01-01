// A triangle on a screen
// One pixel each clock edge: three sums say on which side of each of the triangle's edges it lies, as in a graphics chip. The switches say how far it moves from one picture to the next; the number is how many pixels the last one lit.
module board(input clk, input rst, input [3:0] sw, input [3:0] btn, output [3:0] led, output [15:0] hex, output [5:0] pixel_x, output [4:0] pixel_y, output pixel);
  reg [5:0] x;
  reg [4:0] y;
  reg [4:0] shift;
  reg [15:0] lit, last;
  wire signed [11:0] u = $signed({6'b0, x}) - $signed({7'b0, shift}), v = $signed({7'b0, y});
  wire signed [11:0] a = (u - 6) * 6 - (v - 4) * 30, b = (u - 36) * 18 + (v - 10) * 20, c = (v - 28) * 10 - (u - 16) * 24;
  assign pixel = a <= 0 && b <= 0 && c <= 0;
  always @(posedge clk)
    if (rst) begin x <= 0; y <= 0; shift <= 0; lit <= 0; last <= 0; end
    else begin
      x <= x + 1;
      lit <= lit + pixel;
      if (x == 63) y <= y + 1;
      if (x == 63 && y == 31) begin last <= lit + pixel; lit <= 0; shift <= shift + sw; end
    end
  assign pixel_x = x, pixel_y = y, hex = last, led = shift[3:0];
endmodule
