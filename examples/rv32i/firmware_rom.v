// The program, and the text it prints from word 128 on, a character a word: change the characters and the chip says something else (end it with a 0, and the
// testbench wants to hear the same). One port is for the instructions, one for what the program loads.
module firmware_rom(input [7:0] a, input [7:0] b, output reg [31:0] y, output reg [31:0] z);
  always @* y = word(a);
  always @* z = word(b);

  function [31:0] word(input [7:0] at);
    case (at)
      8'd0: word = 32'h20000513;  // li a0, 0x200        ; where the text is, in this memory
      8'd1: word = 32'h100005b7;  // lui a1, 0x10000     ; the other memory, which can be written
      8'd2: word = 32'h00058613;  // mv a2, a1
      8'd3: word = 32'h00052283;  // lw t0, 0(a0)        ; copy the text there, a character a word
      8'd4: word = 32'h00562023;  // sw t0, 0(a2)
      8'd5: word = 32'h00450513;  // addi a0, a0, 4
      8'd6: word = 32'h00460613;  // addi a2, a2, 4
      8'd7: word = 32'hfe0298e3;  // bnez t0, -16        ; until the 0 that ends it
      8'd8: word = 32'h200006b7;  // lui a3, 0x20000     ; the serial port
      8'd9: word = 32'h00058613;  // mv a2, a1
      8'd10: word = 32'h00062283;  // lw t0, 0(a2)        ; then send it from there
      8'd11: word = 32'h00028863;  // beqz t0, +16
      8'd12: word = 32'h0056a023;  // sw t0, 0(a3)
      8'd13: word = 32'h00460613;  // addi a2, a2, 4
      8'd14: word = 32'hff1ff06f;  // j -16
      8'd15: word = 32'h00000073;  // ecall               ; done: the processor stops
      8'd128: word = "H";
      8'd129: word = "e";
      8'd130: word = "l";
      8'd131: word = "l";
      8'd132: word = "o";
      8'd133: word = ",";
      8'd134: word = " ";
      8'd135: word = "w";
      8'd136: word = "o";
      8'd137: word = "r";
      8'd138: word = "l";
      8'd139: word = "d";
      8'd140: word = "!";
      8'd141: word = 32'd10;  // end of line
      default: word = 32'h0;
    endcase
  endfunction
endmodule
