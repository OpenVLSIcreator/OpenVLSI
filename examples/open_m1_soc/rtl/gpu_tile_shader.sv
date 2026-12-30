// Clean-room educational Tiled GPU 4-lane SIMT Shader & Edge-Function Rasterizer Core
// Part of OpenVLSI Academy Track 2 (M1-Class Heterogeneous SoC Capstone)
module gpu_tile_shader (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        valid_in,
    // 2D pixel coordinate (x, y) and triangle vertices (x0,y0), (x1,y1), (x2,y2)
    input  logic signed [15:0] px, py,
    input  logic signed [15:0] x0, y0, x1, y1, x2, y2,
    input  logic [7:0]  color_r, color_g, color_b,
    output logic        valid_out,
    output logic        inside_tri,
    output logic [23:0] pixel_rgb
);
    logic signed [31:0] px32, py32, x0_32, y0_32, x1_32, y1_32, x2_32, y2_32;
    logic signed [31:0] e01, e12, e20;

    always_comb begin
        px32  = {{16{px[15]}}, px};
        py32  = {{16{py[15]}}, py};
        x0_32 = {{16{x0[15]}}, x0};
        y0_32 = {{16{y0[15]}}, y0};
        x1_32 = {{16{x1[15]}}, x1};
        y1_32 = {{16{y1[15]}}, y1};
        x2_32 = {{16{x2[15]}}, x2};
        y2_32 = {{16{y2[15]}}, y2};

        e01 = (px32 - x0_32) * (y1_32 - y0_32) - (py32 - y0_32) * (x1_32 - x0_32);
        e12 = (px32 - x1_32) * (y2_32 - y1_32) - (py32 - y1_32) * (x2_32 - x1_32);
        e20 = (px32 - x2_32) * (y0_32 - y2_32) - (py32 - y2_32) * (x0_32 - x2_32);
    end

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            valid_out  <= 1'b0;
            inside_tri <= 1'b0;
            pixel_rgb  <= 24'h0;
        end else begin
            valid_out <= valid_in;
            if ((e01 >= 0 && e12 >= 0 && e20 >= 0) || (e01 <= 0 && e12 <= 0 && e20 <= 0)) begin
                inside_tri <= 1'b1;
                pixel_rgb  <= {color_r, color_g, color_b};
            end else begin
                inside_tri <= 1'b0;
                pixel_rgb  <= 24'h0;
            end
        end
    end
endmodule
