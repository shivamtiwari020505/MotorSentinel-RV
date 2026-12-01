`timescale 1ns/1ps

// First Icicle integration: register access only, no external I/O or motor path.
// CoreAPB3 selects the slot; only the low address byte is decoded here.
module motorsentinel_bringup_apb (
    input  logic        PCLK,
    input  logic        PRESETn,
    input  logic        PSEL,
    input  logic        PENABLE,
    input  logic        PWRITE,
    input  logic [31:0] PADDR,
    input  logic [31:0] PWDATA,
    output logic [31:0] PRDATA,
    output logic        PREADY,
    output logic        PSLVERR
);
    logic [31:0] scratch_q;
    logic [31:0] cycles_q;
    logic [31:0] writes_q;

    assign PREADY = 1'b1;
    assign PSLVERR = 1'b0;

    always_ff @(posedge PCLK or negedge PRESETn) begin
        if (!PRESETn) begin
            scratch_q <= 0;
            cycles_q <= 0;
            writes_q <= 0;
        end else begin
            cycles_q <= cycles_q + 1'b1;
            if (PSEL && PENABLE && PWRITE && PADDR[7:0] == 8'h04) begin
                scratch_q <= PWDATA;
                writes_q <= writes_q + 1'b1;
            end
        end
    end

    always_comb begin
        case (PADDR[7:0])
            8'h00: PRDATA = 32'h4d53_b001; // "MS", bring-up ABI v1
            8'h04: PRDATA = scratch_q;
            8'h08: PRDATA = cycles_q;
            8'h0c: PRDATA = writes_q;
            default: PRDATA = 0;
        endcase
    end
endmodule
