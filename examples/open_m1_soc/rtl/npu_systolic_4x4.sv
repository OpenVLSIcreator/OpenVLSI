// Clean-room educational 4x4 INT8 Weight-Stationary Systolic Array NPU core
// Uses packed vector ports for universal Yosys / Verilator / Vivado / OpenROAD synthesis.
// Part of OpenVLSI Academy Track 2 (M1-Class Heterogeneous SoC Capstone)
module npu_systolic_4x4 (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        clear_acc,
    input  logic        load_w,
    input  logic [1:0]  w_row,
    input  logic [31:0] w_in_flat,     // 4 x signed 8-bit weights: lane c at [8*c +: 8]
    input  logic        en_mac,
    input  logic [31:0] act_in_flat,   // 4 x signed 8-bit activations: lane r at [8*r +: 8]
    output logic [127:0] acc_out_flat  // 4 x signed 32-bit accumulators: lane c at [32*c +: 32]
);
    logic signed [7:0]  weight [0:15];
    logic signed [31:0] acc    [0:3];

    logic signed [7:0] w_lane   [0:3];
    logic signed [7:0] act_lane [0:3];
    always_comb begin
        w_lane[0]   = $signed(w_in_flat[7:0]);
        w_lane[1]   = $signed(w_in_flat[15:8]);
        w_lane[2]   = $signed(w_in_flat[23:16]);
        w_lane[3]   = $signed(w_in_flat[31:24]);
        act_lane[0] = $signed(act_in_flat[7:0]);
        act_lane[1] = $signed(act_in_flat[15:8]);
        act_lane[2] = $signed(act_in_flat[23:16]);
        act_lane[3] = $signed(act_in_flat[31:24]);
    end

    function automatic logic signed [31:0] mul8_to_32(input logic signed [7:0] a, input logic signed [7:0] b);
        logic signed [15:0] p;
        begin
            p = a * b;
            mul8_to_32 = {{16{p[15]}}, p};
        end
    endfunction

    integer r, c;
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            for (r = 0; r < 4; r = r + 1) begin
                acc[r] <= 32'sd0;
                for (c = 0; c < 4; c = c + 1) weight[r * 4 + c] <= 8'sd0;
            end
        end else begin
            if (load_w) begin
                for (c = 0; c < 4; c = c + 1) weight[{w_row, c[1:0]}] <= w_lane[c];
            end
            if (clear_acc) begin
                for (c = 0; c < 4; c = c + 1) acc[c] <= 32'sd0;
            end else if (en_mac) begin
                for (c = 0; c < 4; c = c + 1) begin
                    acc[c] <= acc[c]
                            + mul8_to_32(act_lane[0], weight[0 * 4 + c])
                            + mul8_to_32(act_lane[1], weight[1 * 4 + c])
                            + mul8_to_32(act_lane[2], weight[2 * 4 + c])
                            + mul8_to_32(act_lane[3], weight[3 * 4 + c]);
                end
            end
        end
    end

    assign acc_out_flat = {acc[3], acc[2], acc[1], acc[0]};
endmodule
