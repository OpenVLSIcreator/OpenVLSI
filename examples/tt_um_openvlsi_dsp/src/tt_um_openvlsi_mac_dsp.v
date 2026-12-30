`default_nettype none

// Tiny Tapeout IHP SG13G2 (TTIHP27a) 1x1 Tile Design (202.08 x 154.98 um)
// 4-Tap Programmable Signed 8-Bit Time-Multiplexed FIR Filter + 1st-Order Sigma-Delta PDM DAC
module tt_um_openvlsi_mac_dsp (
    input  wire [7:0] ui_in,    // Dedicated inputs: signed 8-bit sample or tap coefficient
    output wire [7:0] uo_out,   // Dedicated outputs: signed 8-bit saturating FIR output
    input  wire [7:0] uio_in,   // IOs: [0]=cfg_we, [2:1]=tap_addr, [3]=sample_valid, [4]=bypass
    output wire [7:0] uio_out,  // IOs: [5]=dac_pdm, [6]=sat_flag, [7]=valid_out
    output wire [7:0] uio_oe,   // IO enable mask: bits 7:5 output, bits 4:0 input
    input  wire       ena,      // Always 1 when the design is powered
    input  wire       clk,      // 50 MHz system clock
    input  wire       rst_n     // Active-low synchronous reset
);

    wire       cfg_we       = uio_in[0];
    wire [1:0] tap_addr     = uio_in[2:1];
    wire       sample_valid = uio_in[3];
    wire       bypass       = uio_in[4];

    // Programmable signed 8-bit filter coefficients (reset to 4-tap moving average: +64 each)
    reg signed [7:0]  coeff0, coeff1, coeff2, coeff3;
    // 4-sample shift register
    reg signed [7:0]  x0, x1, x2, x3;

    // Folded 4-cycle MAC state (shares a single 8x8 signed multiplier to fit a 1x1 tile)
    reg               busy;
    reg        [1:0]  phase;
    reg signed [17:0] acc;

    // Output and 1st-order sigma-delta PDM DAC state
    reg signed [7:0]  y_out;
    reg               sat_reg;
    reg               valid_reg;
    reg        [7:0]  dac_acc;
    reg               dac_bit;

    reg signed [7:0]  cur_x;
    reg signed [7:0]  cur_c;
    always @(*) begin
        case (phase)
            2'd0: begin cur_x = x0; cur_c = coeff0; end
            2'd1: begin cur_x = x1; cur_c = coeff1; end
            2'd2: begin cur_x = x2; cur_c = coeff2; end
            default: begin cur_x = x3; cur_c = coeff3; end
        endcase
    end

    wire signed [15:0] prod      = cur_x * cur_c;
    wire signed [17:0] acc_next  = (phase == 2'd0) ? {{2{prod[15]}}, prod}
                                                   : (acc + {{2{prod[15]}}, prod});
    wire signed [9:0]  scaled    = acc_next[17:8];
    wire               sat_hi    = (scaled > 10'sd127);
    wire               sat_lo    = (scaled < -10'sd128);
    wire signed [7:0]  sat_val   = sat_hi ? 8'sd127 : (sat_lo ? -8'sd128 : scaled[7:0]);

    // Unsigned offset-binary value for 1st-order sigma-delta PDM DAC (0..255)
    wire [7:0] dac_in   = {~y_out[7], y_out[6:0]};
    wire [8:0] dac_next = {1'b0, dac_acc} + {1'b0, dac_in};

    always @(posedge clk) begin
        if (!rst_n) begin
            coeff0    <= 8'sd64;
            coeff1    <= 8'sd64;
            coeff2    <= 8'sd64;
            coeff3    <= 8'sd64;
            x0        <= 8'sd0;
            x1        <= 8'sd0;
            x2        <= 8'sd0;
            x3        <= 8'sd0;
            busy      <= 1'b0;
            phase     <= 2'd0;
            acc       <= 18'sd0;
            y_out     <= 8'sd0;
            sat_reg   <= 1'b0;
            valid_reg <= 1'b0;
            dac_acc   <= 8'd0;
            dac_bit   <= 1'b0;
        end else if (ena) begin
            valid_reg <= 1'b0;

            if (cfg_we) begin
                case (tap_addr)
                    2'd0: coeff0 <= ui_in;
                    2'd1: coeff1 <= ui_in;
                    2'd2: coeff2 <= ui_in;
                    2'd3: coeff3 <= ui_in;
                endcase
            end else if (busy) begin
                acc <= acc_next;
                if (phase == 2'd3) begin
                    busy      <= 1'b0;
                    phase     <= 2'd0;
                    y_out     <= sat_val;
                    sat_reg   <= sat_hi || sat_lo;
                    valid_reg <= 1'b1;
                end else begin
                    phase <= phase + 2'd1;
                end
            end else if (sample_valid) begin
                x0 <= ui_in;
                x1 <= x0;
                x2 <= x1;
                x3 <= x2;
                if (bypass) begin
                    y_out     <= ui_in;
                    sat_reg   <= 1'b0;
                    valid_reg <= 1'b1;
                end else begin
                    busy  <= 1'b1;
                    phase <= 2'd0;
                    acc   <= 18'sd0;
                end
            end

            // Continuous 1st-order sigma-delta PDM DAC modulator
            dac_acc <= dac_next[7:0];
            dac_bit <= dac_next[8];
        end
    end

    assign uo_out  = y_out;
    assign uio_out = {valid_reg, sat_reg, dac_bit, 5'b00000};
    assign uio_oe  = 8'b1110_0000;

    wire _unused = &{1'b0, uio_in[7:5]};

`ifdef FORMAL
    reg f_past_valid = 1'b0;
    always @(posedge clk) begin
        f_past_valid <= 1'b1;
        p_uio_oe_fixed: assert (uio_oe == 8'b1110_0000);
        if (f_past_valid && $past(!rst_n)) begin
            p_reset_clears: assert (uo_out == 8'd0 && !valid_reg && !sat_reg && !busy);
        end
        if (sat_reg) begin
            p_sat_bounds: assert (uo_out == 8'h7F || uo_out == 8'h80);
        end
        c_reach_sat: cover (valid_reg && sat_reg);
    end
`endif

endmodule
`default_nettype wire
