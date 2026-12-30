// Clean-room educational 4x4 INT8 Weight-Stationary Systolic Array NPU core
// Part of OpenVLSI Academy Track 2 (M1-Class Heterogeneous SoC Capstone)
module npu_systolic_4x4 (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        clear_acc,
    input  logic        load_w,
    input  logic [1:0]  w_row,
    input  logic signed [7:0] w_in [0:3],
    input  logic        en_mac,
    input  logic signed [7:0] act_in [0:3],
    output logic signed [31:0] acc_out [0:3]
);
    logic signed [7:0]  weight [0:3][0:3];
    logic signed [31:0] acc    [0:3];

    function automatic logic signed [31:0] mul8_to_32(input logic signed [7:0] a, input logic signed [7:0] b);
        logic signed [15:0] p;
        p = a * b;
        return {{16{p[15]}}, p};
    endfunction

    integer r, c;
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            for (r = 0; r < 4; r = r + 1) begin
                acc[r] <= 32'sd0;
                for (c = 0; c < 4; c = c + 1) weight[r][c] <= 8'sd0;
            end
        end else begin
            if (load_w) begin
                for (c = 0; c < 4; c = c + 1) weight[w_row][c] <= w_in[c];
            end
            if (clear_acc) begin
                for (c = 0; c < 4; c = c + 1) acc[c] <= 32'sd0;
            end else if (en_mac) begin
                for (c = 0; c < 4; c = c + 1) begin
                    acc[c] <= acc[c]
                            + mul8_to_32(act_in[0], weight[0][c])
                            + mul8_to_32(act_in[1], weight[1][c])
                            + mul8_to_32(act_in[2], weight[2][c])
                            + mul8_to_32(act_in[3], weight[3][c]);
                end
            end
        end
    end

    always_comb begin
        for (int j = 0; j < 4; j = j + 1) acc_out[j] = acc[j];
    end
endmodule
