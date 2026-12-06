// Champion Town video engine for the DE10-Nano (Cyclone V SoC)
//
// An Avalon-MM slave (connected to the HPS-to-FPGA bridge) that drives the
// ADV7513 HDMI transmitter at 640x480@60 (320x240 game pixels doubled).
//
// Two ways to make a picture, so ARM and FPGA rendering can be compared on
// identical hardware:
//   MODE 0  "ARM"  : the ARM renders every pixel and writes the whole
//                    320x240 frame into FB; hardware only scans it out.
//   MODE 1  "FPGA" : hardware renders each line itself from a scrolling
//                    64x64 tile map (256 16x16 tiles) plus 64 hardware
//                    sprites, then lays FB on top as a HUD/dialog overlay
//                    (FB pixels equal to KEY are see-through). The ARM only
//                    updates scroll registers and sprite positions.
//
// Lines are rendered into a double line buffer one game line ahead of the
// beam: each game line has 2 VGA lines = 3200 clocks @ 50 MHz of budget; a
// full tiles+64 sprites+overlay line needs at most ~1800.
//
// Byte map (all accesses must be 32-bit words, little-endian pixel order):
//   0x00000  FB        320x240 bytes, stride 320          (19200 words)
//   0x20000  TILES     256 tiles x 16x16 bytes            (16384 words)
//   0x30000  SPRITES   64 patterns x 16x16 bytes          ( 4096 words)
//   0x34000  MAP       64x64 tile indices, row-major      ( 1024 words)
//   0x35000  SPRITE ATTR  64 words: [9:0] x (signed) [19:10] y (signed)
//                         [25:20] pattern [26] flip-x [31] enable
//   0x36000  REGS
//            +0x00 MODE        (0 = ARM framebuffer, 1 = FPGA tiles+sprites)
//            +0x04 SCROLL_X    (pixels, wraps at 1024)
//            +0x08 SCROLL_Y
//            +0x0C KEY         (transparent colour, default 0xE3)
//            +0x10 FRAME       (read: frame counter, ++ at start of vblank)
//            +0x14 STATUS      (read: bit0 = in vblank)
//            +0x18 LINE_CYC    (read: clocks used by the last rendered line)
//            +0x1C MAX_CYC     (read: worst line in the previous frame)
//            +0x20 ID          (read: 0x54494C45 "TILE")
//            +0x24 SPR_DRAWN   (read: sprite-line hits in previous frame)
module video_engine (
    input  wire        clk,            // 50 MHz
    input  wire        reset,

    input  wire [16:0] avs_address,    // word address
    input  wire        avs_write,
    input  wire [31:0] avs_writedata,
    input  wire        avs_read,
    output reg  [31:0] avs_readdata,

    output reg  [23:0] hdmi_d,
    output reg         hdmi_de,
    output reg         hdmi_hs,
    output reg         hdmi_vs,
    output reg         hdmi_clk,
    inout  wire        hdmi_scl,
    inout  wire        hdmi_sda,
    input  wire        hdmi_int
);

    // ------------------------------------------------------------ registers
    reg        mode;
    reg [9:0]  scroll_x, scroll_y;
    reg [7:0]  key;
    reg [31:0] frame;
    reg [15:0] line_cyc, max_cyc, max_cyc_run;
    reg [15:0] spr_hits, spr_hits_run;

    // ------------------------------------------------------- address decode
    wire sel_fb   = (avs_address[16:15] == 2'b00) && (avs_address[14:0] < 15'd19200);
    wire sel_tile = (avs_address[16:14] == 3'b010);
    wire sel_spr  = (avs_address[16:12] == 5'b01100);
    wire sel_map  = (avs_address[16:10] == 7'b0110100);
    wire sel_attr = (avs_address[16:6]  == 11'h350);
    wire sel_reg  = (avs_address[16:4]  == 13'hD80);

    // ------------------------------------------------------------- memories
    // Simple dual-port RAMs: Avalon writes, renderer reads (1-cycle latency).
    reg [31:0] fb_ram   [0:19199];
    reg [31:0] tile_ram [0:16383];
    reg [31:0] spr_ram  [0:4095];
    reg [31:0] map_ram  [0:1023];
    reg [31:0] attr_ram [0:63];
    reg [7:0]  lb_ram   [0:1023];

    reg  [14:0] fb_ra;   reg [31:0] fb_q;
    reg  [13:0] tile_ra; reg [31:0] tile_q;
    reg  [11:0] spr_ra;  reg [31:0] spr_q;
    reg  [9:0]  map_ra;  reg [31:0] map_q;
    reg  [5:0]  attr_ra; reg [31:0] attr_q;
    wire [9:0]  lb_ra;   reg [7:0]  lb_q;
    reg         lb_we;   reg [9:0]  lb_wa;  reg [7:0] lb_wd;

    always @(posedge clk) begin
        if (avs_write && sel_fb)   fb_ram[avs_address[14:0]]   <= avs_writedata;
        if (avs_write && sel_tile) tile_ram[avs_address[13:0]] <= avs_writedata;
        if (avs_write && sel_spr)  spr_ram[avs_address[11:0]]  <= avs_writedata;
        if (avs_write && sel_map)  map_ram[avs_address[9:0]]   <= avs_writedata;
        if (avs_write && sel_attr) attr_ram[avs_address[5:0]]  <= avs_writedata;
        fb_q   <= fb_ram[fb_ra];
        tile_q <= tile_ram[tile_ra];
        spr_q  <= spr_ram[spr_ra];
        map_q  <= map_ram[map_ra];
        attr_q <= attr_ram[attr_ra];
    end

    always @(posedge clk) begin
        if (lb_we) lb_ram[lb_wa] <= lb_wd;
        lb_q <= lb_ram[lb_ra];
    end

    function [7:0] pick;            // byte select, pixel 0 in bits [7:0]
        input [31:0] w;
        input [1:0]  b;
        case (b)
            2'd0: pick = w[7:0];
            2'd1: pick = w[15:8];
            2'd2: pick = w[23:16];
            default: pick = w[31:24];
        endcase
    endfunction

    // ---------------------------------------------------------- VGA timing
    reg        pe;                   // 25 MHz pixel enable
    reg [9:0]  hx, vy;
    wire       visible = (hx < 10'd640) && (vy < 10'd480);
    assign     lb_ra = {vy[1], hx[9:1]};

    // render requests: line n is rendered while line n-1 is on screen
    reg        start;
    reg [7:0]  req_line;

    always @(posedge clk) begin
        if (reset) begin
            pe <= 1'b0; hx <= 10'd0; vy <= 10'd0;
            hdmi_de <= 1'b0; hdmi_hs <= 1'b1; hdmi_vs <= 1'b1; hdmi_d <= 24'd0;
            hdmi_clk <= 1'b0; start <= 1'b0; req_line <= 8'd0;
        end else begin
            pe <= ~pe;
            hdmi_clk <= ~pe;         // rising edge mid-way through each pixel
            start <= 1'b0;
            if (pe) begin
                hdmi_de <= visible;
                hdmi_d  <= visible ? {lb_q[7:5], lb_q[7:5], lb_q[7:6],
                                      lb_q[4:2], lb_q[4:2], lb_q[4:3],
                                      lb_q[1:0], lb_q[1:0], lb_q[1:0], lb_q[1:0]} : 24'd0;
                hdmi_hs <= ~((hx >= 10'd656) && (hx < 10'd752));
                hdmi_vs <= ~((vy >= 10'd490) && (vy < 10'd492));
                if (hx == 10'd0) begin
                    if (vy == 10'd524) begin
                        start <= 1'b1; req_line <= 8'd0;
                    end else if (!vy[0] && vy < 10'd478) begin
                        start <= 1'b1; req_line <= vy[8:1] + 8'd1;
                    end
                end
                if (hx == 10'd799) begin
                    hx <= 10'd0;
                    vy <= (vy == 10'd524) ? 10'd0 : vy + 10'd1;
                end else begin
                    hx <= hx + 10'd1;
                end
            end
        end
    end

    // ------------------------------------------------------- line renderer
    localparam R_IDLE = 3'd0, R_BG = 3'd1, R_SATTR = 3'd2, R_SCHK = 3'd3,
               R_SPIX = 3'd4, R_OV = 3'd5, R_DONE = 3'd6;
    reg [2:0]  rs;
    reg [7:0]  rl;                  // line being rendered
    reg [8:0]  cnt;                 // pixel counter for passes
    reg [15:0] cyc;
    reg        rmode;
    reg [9:0]  rsx, rsy;            // latched scroll for this line

    // pipeline stage registers
    reg        p1_v, p2_v;
    reg [8:0]  p1_x, p2_x;
    reg [1:0]  p1_mb, p2_tb;
    reg [3:0]  p1_row, p1_col;

    reg [6:0]  sidx;                // sprite index 0..64
    reg [3:0]  srow;
    reg [5:0]  spat;
    reg        sflip;
    reg signed [10:0] ssx;
    reg        s1_v;
    reg [1:0]  s1_b;
    reg signed [10:0] s1_x;

    reg        o1_v;
    reg [8:0]  o1_x;
    reg [1:0]  o1_b;

    wire [9:0] bg_wx  = {1'b0, cnt} + rsx;
    wire [9:0] bg_wy  = {2'b00, rl} + rsy;
    wire [11:0] map_idx = {bg_wy[9:4], bg_wx[9:4]};
    wire [7:0] map_tile = pick(map_q, p1_mb);
    wire [15:0] tile_byte = {map_tile, p1_row, p1_col};

    wire signed [10:0] a_x = {attr_q[9], attr_q[9:0]};
    wire signed [10:0] a_y = {attr_q[19], attr_q[19:10]};
    wire signed [11:0] a_row = $signed({4'b0000, rl}) - a_y;
    wire [3:0] scol = sflip ? (4'd15 - cnt[3:0]) : cnt[3:0];

    wire [16:0] ov_byte = {rl, 8'd0} + {rl, 6'd0} + cnt;   // rl*320 + x

    always @(*) begin
        map_ra  = map_idx[11:2];
        tile_ra = tile_byte[15:2];
        attr_ra = sidx[5:0];
        spr_ra  = {spat, srow, scol} >> 2;
        fb_ra   = ov_byte[16:2];
    end

    wire [7:0] sp_pix = pick(spr_q, s1_b);
    wire [7:0] ov_pix = pick(fb_q, o1_b);

    always @(posedge clk) begin
        if (reset) begin
            rs <= R_IDLE; lb_we <= 1'b0; cyc <= 16'd0;
            p1_v <= 1'b0; p2_v <= 1'b0; s1_v <= 1'b0; o1_v <= 1'b0;
            line_cyc <= 16'd0;
        end else begin
            lb_we <= 1'b0;
            if (rs != R_IDLE) cyc <= cyc + 16'd1;
            case (rs)
            R_IDLE: if (start) begin
                rl <= req_line; cnt <= 9'd0; cyc <= 16'd0;
                rmode <= mode; rsx <= scroll_x; rsy <= scroll_y;
                p1_v <= 1'b0; p2_v <= 1'b0; o1_v <= 1'b0;
                rs <= mode ? R_BG : R_OV;
            end
            // ---- background: 3-stage pipeline, one pixel per clock
            R_BG: begin
                p1_v   <= (cnt < 9'd320);
                p1_x   <= cnt;
                p1_mb  <= map_idx[1:0];
                p1_row <= bg_wy[3:0];
                p1_col <= bg_wx[3:0];
                p2_v   <= p1_v;
                p2_x   <= p1_x;
                p2_tb  <= tile_byte[1:0];
                if (p2_v) begin
                    lb_we <= 1'b1; lb_wa <= {rl[0], p2_x}; lb_wd <= pick(tile_q, p2_tb);
                end
                if (cnt < 9'd320) cnt <= cnt + 9'd1;
                else if (!p1_v && !p2_v) begin sidx <= 7'd0; rs <= R_SATTR; end
            end
            // ---- sprites: fetch attribute, test the line, draw 16 pixels
            R_SATTR: begin
                s1_v <= 1'b0;
                if (sidx == 7'd64) begin cnt <= 9'd0; rs <= R_OV; end
                else rs <= R_SCHK;               // attr_q valid next cycle
            end
            R_SCHK: begin
                if (attr_q[31] && a_row >= 0 && a_row < 16) begin
                    srow  <= a_row[3:0];
                    spat  <= attr_q[25:20];
                    sflip <= attr_q[26];
                    ssx   <= a_x;
                    cnt   <= 9'd0;
                    spr_hits_run <= spr_hits_run + 16'd1;
                    rs    <= R_SPIX;
                end else begin
                    sidx <= sidx + 7'd1;
                    rs   <= R_SATTR;
                end
            end
            R_SPIX: begin
                s1_v <= (cnt < 9'd16);
                s1_b <= scol[1:0];
                s1_x <= ssx + $signed({7'd0, cnt[3:0]});
                if (s1_v && sp_pix != key && s1_x >= 0 && s1_x < 320) begin
                    lb_we <= 1'b1; lb_wa <= {rl[0], s1_x[8:0]}; lb_wd <= sp_pix;
                end
                if (cnt < 9'd16) cnt <= cnt + 9'd1;
                else if (!s1_v) begin sidx <= sidx + 7'd1; rs <= R_SATTR; end
            end
            // ---- overlay / ARM framebuffer copy
            R_OV: begin
                o1_v <= (cnt < 9'd320);
                o1_x <= cnt;
                o1_b <= ov_byte[1:0];
                if (o1_v && (!rmode || ov_pix != key)) begin
                    lb_we <= 1'b1; lb_wa <= {rl[0], o1_x}; lb_wd <= ov_pix;
                end
                if (cnt < 9'd320) cnt <= cnt + 9'd1;
                else if (!o1_v) rs <= R_DONE;
            end
            R_DONE: begin
                line_cyc <= cyc;
                if (cyc > max_cyc_run) max_cyc_run <= cyc;
                rs <= R_IDLE;
            end
            default: rs <= R_IDLE;
            endcase

            // frame statistics, latched at the start of vblank
            if (pe && hx == 10'd0 && vy == 10'd480) begin
                max_cyc <= max_cyc_run; max_cyc_run <= 16'd0;
                spr_hits <= spr_hits_run; spr_hits_run <= 16'd0;
            end
        end
    end

    // ----------------------------------------------- register reads/writes
    always @(posedge clk) begin
        if (reset) begin
            mode <= 1'b0; scroll_x <= 10'd0; scroll_y <= 10'd0; key <= 8'hE3;
            frame <= 32'd0; avs_readdata <= 32'd0;
        end else begin
            if (pe && hx == 10'd0 && vy == 10'd480) frame <= frame + 32'd1;
            if (avs_write && sel_reg) begin
                case (avs_address[3:0])
                    4'd0: mode     <= avs_writedata[0];
                    4'd1: scroll_x <= avs_writedata[9:0];
                    4'd2: scroll_y <= avs_writedata[9:0];
                    4'd3: key      <= avs_writedata[7:0];
                    default: ;
                endcase
            end
            if (avs_read) begin
                if (sel_reg) begin
                    case (avs_address[3:0])
                        4'd0: avs_readdata <= {31'd0, mode};
                        4'd1: avs_readdata <= {22'd0, scroll_x};
                        4'd2: avs_readdata <= {22'd0, scroll_y};
                        4'd3: avs_readdata <= {24'd0, key};
                        4'd4: avs_readdata <= frame;
                        4'd5: avs_readdata <= {31'd0, vy >= 10'd480};
                        4'd6: avs_readdata <= {16'd0, line_cyc};
                        4'd7: avs_readdata <= {16'd0, max_cyc};
                        4'd8: avs_readdata <= 32'h54494C45;
                        4'd9: avs_readdata <= {16'd0, spr_hits};
                        default: avs_readdata <= 32'd0;
                    endcase
                end else begin
                    avs_readdata <= 32'd0;
                end
            end
        end
    end

    // ------------------------------------------- ADV7513 configuration
    adv7513_init u_init (
        .clk (clk), .reset (reset), .scl (hdmi_scl), .sda (hdmi_sda), .hpd_int (hdmi_int)
    );

endmodule
