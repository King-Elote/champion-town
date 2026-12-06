// Configures the ADV7513 HDMI transmitter over I2C (address 0x72) for
// 24-bit RGB 4:4:4 input with separate syncs. The register list is written
// at start-up and then again about once a second, so a monitor that is
// plugged in later (which powers the chip's TX side down) still comes up.
module adv7513_init (
    input  wire clk,        // 50 MHz
    input  wire reset,
    inout  wire scl,
    inout  wire sda,
    input  wire hpd_int     // unused; periodic re-init covers hot-plug
);
    localparam NREG = 14;

    function [15:0] lut;    // {register, value}
        input [3:0] i;
        case (i)
            4'd0:  lut = 16'hD6C0;   // force HPD high (works with any cable)
            4'd1:  lut = 16'h4110;   // power up
            4'd2:  lut = 16'h9803;   // required fixed values (datasheet)
            4'd3:  lut = 16'h9AE0;
            4'd4:  lut = 16'h9C30;
            4'd5:  lut = 16'h9D61;
            4'd6:  lut = 16'hA2A4;
            4'd7:  lut = 16'hA3A4;
            4'd8:  lut = 16'hE0D0;
            4'd9:  lut = 16'hF900;
            4'd10: lut = 16'h1500;   // input: 24-bit RGB 4:4:4, separate syncs
            4'd11: lut = 16'h1630;   // output 4:4:4, 8 bits per colour
            4'd12: lut = 16'h1700;   // 4:3 aspect
            default: lut = 16'hAF06; // HDMI mode
        endcase
    endfunction

    // 400 kHz quarter-bit tick -> 100 kHz SCL
    reg [6:0]  div;
    wire       tick = (div == 7'd124);
    always @(posedge clk) div <= (reset || tick) ? 7'd0 : div + 7'd1;

    reg scl_o, sda_o;
    assign scl = scl_o ? 1'bz : 1'b0;
    assign sda = sda_o ? 1'bz : 1'b0;

    localparam S_WAIT = 2'd0, S_START = 2'd1, S_BITS = 2'd2, S_STOP = 2'd3;
    reg [1:0]  st;
    reg [1:0]  q;            // quarter within a bit
    reg [4:0]  bitn;         // 0..26
    reg [26:0] sh;
    reg [3:0]  ri;
    reg [19:0] wait_cnt;     // in 2.5 us ticks (400000 = 1 s)
    wire [15:0] cur = lut(ri);

    always @(posedge clk) begin
        if (reset) begin
            st <= S_WAIT; scl_o <= 1'b1; sda_o <= 1'b1;
            ri <= 4'd0; wait_cnt <= 20'd4000; q <= 2'd0; bitn <= 5'd0;
        end else if (tick) begin
            case (st)
            S_WAIT: begin
                scl_o <= 1'b1; sda_o <= 1'b1;
                if (wait_cnt != 0) wait_cnt <= wait_cnt - 20'd1;
                else begin
                    sh <= {8'h72, 1'b1, cur[15:8], 1'b1, cur[7:0], 1'b1};
                    q <= 2'd0; st <= S_START;
                end
            end
            S_START: begin
                case (q)
                    2'd0: begin sda_o <= 1'b1; scl_o <= 1'b1; end
                    2'd1: sda_o <= 1'b0;
                    2'd2: scl_o <= 1'b0;
                    2'd3: begin bitn <= 5'd0; st <= S_BITS; end
                endcase
                q <= q + 2'd1;
            end
            S_BITS: begin
                case (q)
                    2'd0: scl_o <= 1'b0;
                    2'd1: sda_o <= sh[26];
                    2'd2: scl_o <= 1'b1;
                    2'd3: begin
                        sh <= {sh[25:0], 1'b1};
                        if (bitn == 5'd26) st <= S_STOP;
                        else bitn <= bitn + 5'd1;
                    end
                endcase
                q <= q + 2'd1;
            end
            S_STOP: begin
                case (q)
                    2'd0: scl_o <= 1'b0;
                    2'd1: sda_o <= 1'b0;
                    2'd2: scl_o <= 1'b1;
                    2'd3: begin
                        sda_o <= 1'b1;
                        if (ri == NREG - 1) begin ri <= 4'd0; wait_cnt <= 20'd400000; end
                        else begin ri <= ri + 4'd1; wait_cnt <= 20'd10; end
                        st <= S_WAIT;
                    end
                endcase
                q <= q + 2'd1;
            end
            endcase
        end
    end
endmodule
