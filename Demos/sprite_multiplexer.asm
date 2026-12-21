; ============================================================================
; C64 16-Sprite Multiplexer Demo with Automatic >8-Per-Line Flashing
; Assembler: ca65 / ld65 (cc65 suite, c64-asm.cfg)
; Target:    Commodore 64 (PAL VIC-II)
;
; Features:
;   - 16 independent multicolor animated sprites gliding smoothly across the
;     entire 320x200 screen (4 shapes: Orb, 4-Point Star, Faceted Gem, Ship).
;   - Stable insertion sort by Y + bidirectional greedy slot scheduler with
;     30-scanline minimum slot reuse gap (21px sprite + 9 scanline margin).
;   - When <= 8 sprites share a horizontal band, all 16 render simultaneously
;     at 50 Hz.
;   - When > 8 sprites overlap the same horizontal band, the bidirectional
;     forward/backward pass alternates overflowing sprites cleanly every frame
;     (25 Hz flash) while keeping non-conflicting sprites solid at 50 Hz.
;   - Press SPACEBAR to toggle between Free Roam (periodic convergence) and
;     16-On-One-Line Test Mode (all 16 sprites aligned horizontally).
; ============================================================================

.setcpu "6502"

; Map ASCII 'A'..'Z' to C64 screen codes $01..$1A
.repeat 26, ch
    .charmap $41 + ch, $01 + ch
.endrepeat

; ----------------------------------------------------------------------------
; Constants & Hardware Registers
; ----------------------------------------------------------------------------
NUM_SPRITES     = 16
MIN_Y_GAP       = 30            ; 21px sprite height + 9 scanline safety margin
IRQ_TOP_LINE    = 38            ; $26: well before top visible sprite (Y=52)
IRQ_BOT_LINE    = 250           ; $FA: start of vertical border / frame tick
TEST_LINE_Y     = 136           ; Center scanline for SPACE 16-on-1-line test

CPU_PORT        = $01
SCREEN_RAM      = $0400
SPRITE_PTRS     = $07F8
SPRITE_DEST     = $2000         ; 4 sprite shapes at $2000..$20FF (ptrs $80..$83)
COLOR_RAM       = $D800

VIC_SPR_X       = $D000
VIC_SPR_Y       = $D001
VIC_SPR_X_MSB   = $D010
VIC_CTRL1       = $D011
VIC_RASTER      = $D012
VIC_SPR_ENA     = $D015
VIC_CTRL2       = $D016
VIC_SPR_EXPY    = $D017
VIC_MEMPTR      = $D018
VIC_IRQ_STATUS  = $D019
VIC_IRQ_ENABLE  = $D01A
VIC_SPR_PRIO    = $D01B
VIC_SPR_MC      = $D01C
VIC_SPR_EXPX    = $D01D
VIC_BORDER_COL  = $D020
VIC_BG_COL      = $D021
VIC_SPR_MC0     = $D025
VIC_SPR_MC1     = $D026
VIC_SPR_COL0    = $D027

CIA1_PORTA      = $DC00
CIA1_PORTB      = $DC01
CIA1_DDRA       = $DC02
CIA1_DDRB       = $DC03
CIA1_ICR        = $DC0D
CIA2_PORTA      = $DD00
CIA2_ICR        = $DD0D

NMI_VEC         = $FFFA
IRQ_VEC         = $FFFE

SPR_BASE_PTR    = $80           ; $2000 / 64

; ----------------------------------------------------------------------------
; PRG Load Address & BASIC SYS Stub (c64-asm.cfg)
; ----------------------------------------------------------------------------
.segment "LOADADDR"
    .export __LOADADDR__: absolute = 1
    .word $0801

.segment "EXEHDR"
    .word @basic_end            ; Link to next BASIC line ($080B)
    .word 10                    ; Line 10
    .byte $9E                   ; SYS token
    .byte "2061", $00           ; $080D in decimal + EOL
@basic_end:
    .word $0000                 ; End of BASIC program

; ----------------------------------------------------------------------------
; Zero Page State & Multiplexer Tables (fast access, fits inside $02..$FF)
; ----------------------------------------------------------------------------
.segment "ZEROPAGE"
frame_flag:     .res 1
flicker_dir:    .res 1
disp_count:     .res 1
rev_count:      .res 1
next_spr:       .res 1
cur_msb:        .res 1
mux_target_y:   .res 1
sort_key:       .res 1
sort_key_y:     .res 1
sort_j:         .res 1
tmp_spr:        .res 1
tmp_y:          .res 1
test_mode:      .res 1
space_prev:     .res 1
anim_tick:      .res 1

slot_y:         .res 8
sorted_idx:     .res NUM_SPRITES
disp_idx:       .res NUM_SPRITES
rev_idx:        .res NUM_SPRITES

spr_x_lo:       .res NUM_SPRITES
spr_x_hi:       .res NUM_SPRITES
spr_y:          .res NUM_SPRITES
spr_xp:         .res NUM_SPRITES
spr_yp:         .res NUM_SPRITES

disp_x_lo:      .res NUM_SPRITES
disp_x_hi_bit:  .res NUM_SPRITES
disp_y:         .res NUM_SPRITES
disp_col:       .res NUM_SPRITES
disp_ptr:       .res NUM_SPRITES
disp_irq_y:     .res NUM_SPRITES

; ----------------------------------------------------------------------------
; Program Entry & Initialization
; ----------------------------------------------------------------------------
.segment "CODE"
start:
    .assert start = 2061, error, "start must be at $080D (2061)"

    sei

    ; Disable CIA1/CIA2 interrupts and clear any pending flags
    lda #$7F
    sta CIA1_ICR
    sta CIA2_ICR
    lda CIA1_ICR
    lda CIA2_ICR

    ; Configure CIA1 keyboard port directions (Port A out, Port B in)
    lda #$FF
    sta CIA1_DDRA
    lda #$00
    sta CIA1_DDRB

    ; Bank out BASIC & KERNAL ROMs, keep I/O at $D000-$DFFF and RAM vectors
    lda #$35
    sta CPU_PORT

    ; Install safe NMI stub
    lda #<nmi_handler
    sta NMI_VEC
    lda #>nmi_handler
    sta NMI_VEC + 1

    ; Select VIC Bank 0 ($0000-$3FFF) and standard screen $0400 / charset $1000
    lda CIA2_PORTA
    ora #$03
    sta CIA2_PORTA
    lda #$15
    sta VIC_MEMPTR

    ; Copy 4 multicolor sprite shapes (256 bytes) to $2000-$20FF
    ldx #$00
@copy_sprites:
    lda sprite_shapes, x
    sta SPRITE_DEST, x
    inx
    bne @copy_sprites

    ; Clear screen RAM ($0400-$07E7) and set default color RAM
    ldx #$00
@clear_screen:
    lda #$20
    sta SCREEN_RAM + $000, x
    sta SCREEN_RAM + $100, x
    sta SCREEN_RAM + $200, x
    cpx #$E8
    bcs @skip_scr_tail
    sta SCREEN_RAM + $300, x
@skip_scr_tail:
    lda #$0E
    sta COLOR_RAM + $000, x
    sta COLOR_RAM + $100, x
    sta COLOR_RAM + $200, x
    cpx #$E8
    bcs @skip_col_tail
    sta COLOR_RAM + $300, x
@skip_col_tail:
    inx
    bne @clear_screen

    ; Draw subtle header (row 0) and footer instructions (row 24)
    ldx #39
@draw_hud:
    lda text_header, x
    sta SCREEN_RAM + (0 * 40), x
    lda #$03                    ; Cyan header
    sta COLOR_RAM + (0 * 40), x
    lda text_footer, x
    sta SCREEN_RAM + (24 * 40), x
    lda #$0F                    ; Light grey footer
    sta COLOR_RAM + (24 * 40), x
    dex
    bpl @draw_hud

    ; Initialize zero page state & 16 logical sprites
    lda #$00
    sta frame_flag
    sta flicker_dir
    sta test_mode
    sta space_prev
    sta anim_tick

    ldx #(NUM_SPRITES - 1)
@init_sprites:
    txa
    sta sorted_idx, x
    lda init_xp, x
    sta spr_xp, x
    lda init_yp, x
    sta spr_yp, x
    dex
    bpl @init_sprites

    ; Compute initial positions & display list before enabling IRQs
    jsr update_motion
    jsr sort_sprites
    jsr build_display_list

    ; Configure VIC-II display & multicolor sprite defaults
    lda #$06                    ; Blue border
    sta VIC_BORDER_COL
    lda #$00                    ; Black background
    sta VIC_BG_COL
    lda #$C8                    ; 40 columns
    sta VIC_CTRL2
    lda #$00
    sta VIC_SPR_EXPY
    sta VIC_SPR_EXPX
    sta VIC_SPR_PRIO            ; Sprites appear in front of HUD text
    lda #$FF
    sta VIC_SPR_MC              ; All 8 hardware sprites multicolor
    lda #$0B                    ; Multicolor 0: dark grey outline
    sta VIC_SPR_MC0
    lda #$01                    ; Multicolor 1: white specular highlight
    sta VIC_SPR_MC1

    ; Arm first raster IRQ at IRQ_TOP_LINE (38)
    lda #$1B                    ; 25-row mode, DEN=1, YSCROLL=3, RST8=0
    sta VIC_CTRL1
    lda #IRQ_TOP_LINE
    sta VIC_RASTER
    lda #<irq_top
    sta IRQ_VEC
    lda #>irq_top
    sta IRQ_VEC + 1

    lda #$FF
    sta VIC_IRQ_STATUS
    lda #$01
    sta VIC_IRQ_ENABLE

    cli

; ----------------------------------------------------------------------------
; Main Loop: Runs Once Per Frame After Line 250
; ----------------------------------------------------------------------------
main_loop:
    lda frame_flag
    beq main_loop
    lda #$00
    sta frame_flag

    jsr poll_keyboard
    jsr update_motion
    jsr sort_sprites
    jsr build_display_list
    jmp main_loop

; ----------------------------------------------------------------------------
; Poll SPACEBAR (CIA1 row 7, col 4) with Debounce to Toggle Same-Line Test
; ----------------------------------------------------------------------------
poll_keyboard:
    lda #$7F
    sta CIA1_PORTA
    lda CIA1_PORTB
    and #$10
    bne @space_released

    lda space_prev
    bne @kb_done                ; Already held
    lda #$01
    sta space_prev
    lda test_mode
    eor #$01
    sta test_mode
    jsr update_mode_label
    rts

@space_released:
    lda #$00
    sta space_prev
@kb_done:
    rts

update_mode_label:
    ldx #15
    lda test_mode
    bne @show_test
@show_free:
    lda label_free, x
    sta SCREEN_RAM + (24 * 40) + 24, x
    dex
    bpl @show_free
    rts
@show_test:
    lda label_test, x
    sta SCREEN_RAM + (24 * 40) + 24, x
    dex
    bpl @show_test
    rts

; ----------------------------------------------------------------------------
; Update 16 Logical Sprite Positions (X = 36..291, Y = 52..224 or 136)
; ----------------------------------------------------------------------------
update_motion:
    inc anim_tick
    ldx #(NUM_SPRITES - 1)
@mot_loop:
    ; Advance X phase and compute 9-bit X = 36 + sin_x[xp]
    lda spr_xp, x
    clc
    adc spr_x_spd, x
    sta spr_xp, x
    tay
    lda sin_x, y
    clc
    adc #36
    sta spr_x_lo, x
    lda #$00
    adc #$00
    sta spr_x_hi, x

    ; Advance Y phase regardless of mode so Free Roam resumes smoothly
    lda spr_yp, x
    clc
    adc spr_y_spd, x
    sta spr_yp, x
    tay

    lda test_mode
    bne @flat_y
    lda sin_y172, y
    clc
    adc #52                     ; Y range: 52..224
    bne @store_y                ; always non-zero
@flat_y:
    lda #TEST_LINE_Y
@store_y:
    sta spr_y, x

    dex
    bpl @mot_loop
    rts

; ----------------------------------------------------------------------------
; Stable In-Place Insertion Sort of sorted_idx[0..15] by spr_y
; ----------------------------------------------------------------------------
sort_sprites:
    ldy #$01
@outer:
    lda sorted_idx, y
    sta sort_key
    tax
    lda spr_y, x
    sta sort_key_y

    tya
    tax                         ; X = j = i (1..15)
@inner:
    lda sorted_idx - 1, x
    sta tmp_spr
    stx sort_j
    ldx tmp_spr
    lda spr_y, x
    ldx sort_j
    cmp sort_key_y
    bcc @insert                 ; sorted_idx[j-1] < key -> keep order
    beq @insert                 ; equal -> keep order (stable)
    lda tmp_spr
    sta sorted_idx, x
    dex
    bne @inner
@insert:
    lda sort_key
    sta sorted_idx, x
    iny
    cpy #NUM_SPRITES
    bcc @outer
    rts

; ----------------------------------------------------------------------------
; Bidirectional Greedy Display List Builder
; Alternates forward (top->bottom) and backward (bottom->top) passes each
; frame so >8 sprites overlapping a horizontal band cleanly flash 8-at-a-time
; while non-conflicting sprites remain solid at 50 Hz.
; ----------------------------------------------------------------------------
build_display_list:
    inc flicker_dir
    lda flicker_dir
    and #$01
    bne @odd_pass

    ; --- Even Frame: Forward Greedy Pass (i = 0..15) ---
    lda #$00
    ldx #$07
@clr_even:
    sta slot_y, x
    dex
    bpl @clr_even

    sta disp_count
    ldy #$00
@even_loop:
    ldx sorted_idx, y
    lda spr_y, x
    sta tmp_y
    stx tmp_spr

    lda disp_count
    cmp #$08
    bcc @even_accept            ; First 8 sprites always fit
    and #$07
    tax
    lda tmp_y
    cmp slot_y, x               ; Require cur_y >= prev_y + MIN_Y_GAP
    bcc @even_skip
@even_accept:
    ldx disp_count
    lda tmp_spr
    sta disp_idx, x
    txa
    and #$07
    tax
    lda tmp_y
    clc
    adc #MIN_Y_GAP
    sta slot_y, x
    inc disp_count
@even_skip:
    iny
    cpy #NUM_SPRITES
    bcc @even_loop
    jmp @flatten

    ; --- Odd Frame: Backward Greedy Pass (i = 15..0), Then Reverse ---
@odd_pass:
    lda #$FF
    ldx #$07
@clr_odd:
    sta slot_y, x
    dex
    bpl @clr_odd

    lda #$00
    sta rev_count
    ldy #(NUM_SPRITES - 1)
@odd_loop:
    ldx sorted_idx, y
    lda spr_y, x
    sta tmp_y
    stx tmp_spr

    lda rev_count
    cmp #$08
    bcc @odd_accept
    and #$07
    tax
    lda tmp_y
    clc
    adc #(MIN_Y_GAP - 1)        ; Require cur_y + (MIN_Y_GAP - 1) < slot_y[h]
    cmp slot_y, x
    bcs @odd_skip
@odd_accept:
    ldx rev_count
    lda tmp_spr
    sta rev_idx, x
    txa
    and #$07
    tax
    lda tmp_y
    sta slot_y, x
    inc rev_count
@odd_skip:
    dey
    bpl @odd_loop

    ; Reverse rev_idx[0..rev_count-1] into disp_idx[0..rev_count-1]
    ldx rev_count
    stx disp_count
    beq @flatten_done
    dex
    ldy #$00
@rev_copy:
    lda rev_idx, x
    sta disp_idx, y
    iny
    dex
    bpl @rev_copy

    ; --- Flatten Active Display Arrays for Zero-Overhead IRQ Dispatch ---
@flatten:
    ldy #$00
    cpy disp_count
    bcs @flatten_done
@flat_loop:
    ldx disp_idx, y             ; X = logical sprite id (0..15)
    lda spr_x_lo, x
    sta disp_x_lo, y
    lda spr_y, x
    sta disp_y, y
    lda spr_col, x
    sta disp_col, y
    lda spr_ptr_tbl, x
    sta disp_ptr, y

    ; Precompute hardware slot MSB bit mask (0 or 1 << (y & 7))
    lda spr_x_hi, x
    beq @no_msb
    tya
    and #$07
    tax
    lda bit_set_tbl, x
@no_msb:
    sta disp_x_hi_bit, y

    ; For multiplexed slots (y >= 8), trigger after slot y-8 finishes row 20
    cpy #$08
    bcc @next_flat
    lda disp_y - 8, y
    clc
    adc #22
    sta disp_irq_y, y
@next_flat:
    iny
    cpy disp_count
    bcc @flat_loop
@flatten_done:
    rts

; ----------------------------------------------------------------------------
; NMI Stub
; ----------------------------------------------------------------------------
nmi_handler:
    rti

; ----------------------------------------------------------------------------
; Raster IRQ 1 (Line 38): Load First <= 8 Sprites & Start Multiplex Chain
; ----------------------------------------------------------------------------
irq_top:
    pha
    txa
    pha
    tya
    pha

    lda #$00
    sta cur_msb

    lda disp_count
    cmp #$09
    bcc @top_have_n
    lda #$08
@top_have_n:
    tax
    lda enable_mask_tbl, x
    sta VIC_SPR_ENA
    cpx #$00
    beq @top_chain

    ldy #$00
@top_load_loop:
    lda disp_col, y
    sta VIC_SPR_COL0, y
    lda disp_ptr, y
    sta SPRITE_PTRS, y
    lda cur_msb
    ora disp_x_hi_bit, y
    sta cur_msb

    tya
    asl a
    tax
    lda disp_x_lo, y
    sta VIC_SPR_X, x
    lda disp_y, y
    sta VIC_SPR_Y, x

    iny
    cpy disp_count
    bcs @top_done_load
    cpy #$08
    bcc @top_load_loop
@top_done_load:
    lda cur_msb
    sta VIC_SPR_X_MSB

@top_chain:
    lda disp_count
    cmp #$09
    bcc @top_to_bottom

    lda #$08
    sta next_spr
    lda disp_irq_y + 8
    sta VIC_RASTER
    lda #<irq_mux
    sta IRQ_VEC
    lda #>irq_mux
    sta IRQ_VEC + 1
    jmp @top_ack

@top_to_bottom:
    lda #IRQ_BOT_LINE
    sta VIC_RASTER
    lda #<irq_bottom
    sta IRQ_VEC
    lda #>irq_bottom
    sta IRQ_VEC + 1

@top_ack:
    lda #$01
    sta VIC_IRQ_STATUS
    pla
    tay
    pla
    tax
    pla
    rti

; ----------------------------------------------------------------------------
; Raster IRQ 2 (Dynamic): Reuse Finished Hardware Slots for Sprites 8..15
; ----------------------------------------------------------------------------
irq_mux:
    pha
    txa
    pha
    tya
    pha

    ldy next_spr
@mux_loop:
    tya
    and #$07
    tax                         ; X = hardware sprite slot (0..7)
    lda disp_col, y
    sta VIC_SPR_COL0, x
    lda disp_ptr, y
    sta SPRITE_PTRS, x

    lda cur_msb
    and bit_clr_tbl, x
    ora disp_x_hi_bit, y
    sta cur_msb
    sta VIC_SPR_X_MSB

    txa
    asl a
    tax                         ; X = hardware register offset (0,2..14)
    lda disp_x_lo, y
    sta VIC_SPR_X, x
    lda disp_y, y
    sta VIC_SPR_Y, x

    iny
    cpy disp_count
    bcs @mux_done

    ; Batch sprites whose trigger scanline is already reached or <= 4 lines away
    lda disp_irq_y, y
    sta mux_target_y
    lda VIC_RASTER
    cmp mux_target_y
    bcs @mux_loop               ; Already at/past target scanline
    adc #$04                    ; Carry is clear -> VIC_RASTER + 4
    cmp mux_target_y
    bcc @mux_schedule           ; Safely > 4 scanlines ahead -> reschedule IRQ
@mux_wait:
    lda VIC_RASTER
    cmp mux_target_y
    bcc @mux_wait
    bcs @mux_loop

@mux_schedule:
    sty next_spr
    lda mux_target_y
    sta VIC_RASTER
    lda #$01
    sta VIC_IRQ_STATUS
    jmp @mux_exit

@mux_done:
    lda #IRQ_BOT_LINE
    sta VIC_RASTER
    lda #<irq_bottom
    sta IRQ_VEC
    lda #>irq_bottom
    sta IRQ_VEC + 1
    lda #$01
    sta VIC_IRQ_STATUS

@mux_exit:
    pla
    tay
    pla
    tax
    pla
    rti

; ----------------------------------------------------------------------------
; Raster IRQ 3 (Line 250): Signal Next Frame Logic & Rearm Top IRQ
; ----------------------------------------------------------------------------
irq_bottom:
    pha

    lda #$01
    sta frame_flag

    lda #IRQ_TOP_LINE
    sta VIC_RASTER
    lda #<irq_top
    sta IRQ_VEC
    lda #>irq_top
    sta IRQ_VEC + 1
    lda #$01
    sta VIC_IRQ_STATUS

    pla
    rti

; ----------------------------------------------------------------------------
; Read-Only Data: HUD Text, Sprite Attributes, Lookup Tables, & 4 Shapes
; ----------------------------------------------------------------------------
.segment "RODATA"

text_header:
    .byte "    16-SPRITE MULTIPLEXER - C64 6502    "
text_footer:
    .byte "SPACE: TOGGLE   MODE: FREE ROAM         "
label_free:
    .byte "FREE ROAM       "
label_test:
    .byte "16 ON ONE LINE! "

.assert (text_footer - text_header) = 40, error, "text_header must be 40 chars"
.assert (label_free - text_footer) = 40, error, "text_footer must be 40 chars"
.assert (label_test - label_free) = 16, error, "label_free must be 16 chars"

bit_set_tbl:
    .byte $01, $02, $04, $08, $10, $20, $40, $80
bit_clr_tbl:
    .byte $FE, $FD, $FB, $F7, $EF, $DF, $BF, $7F
enable_mask_tbl:
    .byte $00, $01, $03, $07, $0F, $1F, $3F, $7F, $FF

; 16 distinct bright C64 colors & 4 shape pointers ($80..$83)
spr_col:
    .byte $0A, $07, $03, $0D, $0E, $04, $08, $05
    .byte $0C, $0F, $09, $02, $07, $03, $0A, $0D

spr_ptr_tbl:
    .byte $80, $81, $82, $83, $80, $81, $82, $83
    .byte $80, $81, $82, $83, $80, $81, $82, $83

init_xp:
    .byte $00, $10, $20, $30, $40, $50, $60, $70
    .byte $80, $90, $A0, $B0, $C0, $D0, $E0, $F0
x_spd_base:
spr_x_spd:
    .byte $01, $FF, $02, $FE, $01, $FF, $02, $FE
    .byte $03, $FD, $01, $FF, $02, $FE, $03, $FD

init_yp:
    .byte $88, $88, $10, $10, $78, $78, $F0, $F0
    .byte $88, $10, $78, $F0, $C0, $90, $40, $08
spr_y_spd:
    .byte $01, $01, $02, $02, $FF, $FF, $FE, $FE
    .byte $01, $02, $FF, $FE, $01, $02, $FF, $FE

sin_x:
    .byte $80, $83, $86, $89, $8c, $8f, $92, $95, $98, $9b, $9e, $a2, $a5, $a7, $aa, $ad
    .byte $b0, $b3, $b6, $b9, $bc, $be, $c1, $c4, $c6, $c9, $cb, $ce, $d0, $d3, $d5, $d7
    .byte $da, $dc, $de, $e0, $e2, $e4, $e6, $e8, $ea, $eb, $ed, $ee, $f0, $f1, $f3, $f4
    .byte $f5, $f6, $f8, $f9, $fa, $fa, $fb, $fc, $fd, $fd, $fe, $fe, $fe, $ff, $ff, $ff
    .byte $ff, $ff, $ff, $ff, $fe, $fe, $fe, $fd, $fd, $fc, $fb, $fa, $fa, $f9, $f8, $f6
    .byte $f5, $f4, $f3, $f1, $f0, $ee, $ed, $eb, $ea, $e8, $e6, $e4, $e2, $e0, $de, $dc
    .byte $da, $d7, $d5, $d3, $d0, $ce, $cb, $c9, $c6, $c4, $c1, $be, $bc, $b9, $b6, $b3
    .byte $b0, $ad, $aa, $a7, $a5, $a2, $9e, $9b, $98, $95, $92, $8f, $8c, $89, $86, $83
    .byte $80, $7c, $79, $76, $73, $70, $6d, $6a, $67, $64, $61, $5d, $5a, $58, $55, $52
    .byte $4f, $4c, $49, $46, $43, $41, $3e, $3b, $39, $36, $34, $31, $2f, $2c, $2a, $28
    .byte $25, $23, $21, $1f, $1d, $1b, $19, $17, $15, $14, $12, $11, $0f, $0e, $0c, $0b
    .byte $0a, $09, $07, $06, $05, $05, $04, $03, $02, $02, $01, $01, $01, $00, $00, $00
    .byte $00, $00, $00, $00, $01, $01, $01, $02, $02, $03, $04, $05, $05, $06, $07, $09
    .byte $0a, $0b, $0c, $0e, $0f, $11, $12, $14, $15, $17, $19, $1b, $1d, $1f, $21, $23
    .byte $25, $28, $2a, $2c, $2f, $31, $34, $36, $39, $3b, $3e, $41, $43, $46, $49, $4c
    .byte $4f, $52, $55, $58, $5a, $5d, $61, $64, $67, $6a, $6d, $70, $73, $76, $79, $7c

sin_y172:
    .byte $56, $58, $5a, $5c, $5e, $61, $63, $65, $67, $69, $6b, $6d, $6f, $71, $73, $75
    .byte $77, $79, $7b, $7d, $7f, $80, $82, $84, $86, $88, $89, $8b, $8d, $8e, $90, $91
    .byte $93, $94, $96, $97, $98, $9a, $9b, $9c, $9e, $9f, $a0, $a1, $a2, $a3, $a4, $a5
    .byte $a5, $a6, $a7, $a8, $a8, $a9, $a9, $aa, $aa, $ab, $ab, $ab, $ac, $ac, $ac, $ac
    .byte $ac, $ac, $ac, $ac, $ac, $ab, $ab, $ab, $aa, $aa, $a9, $a9, $a8, $a8, $a7, $a6
    .byte $a5, $a5, $a4, $a3, $a2, $a1, $a0, $9f, $9e, $9c, $9b, $9a, $98, $97, $96, $94
    .byte $93, $91, $90, $8e, $8d, $8b, $89, $88, $86, $84, $82, $80, $7f, $7d, $7b, $79
    .byte $77, $75, $73, $71, $6f, $6d, $6b, $69, $67, $65, $63, $61, $5e, $5c, $5a, $58
    .byte $56, $54, $52, $50, $4e, $4b, $49, $47, $45, $43, $41, $3f, $3d, $3b, $39, $37
    .byte $35, $33, $31, $2f, $2d, $2c, $2a, $28, $26, $24, $23, $21, $1f, $1e, $1c, $1b
    .byte $19, $18, $16, $15, $14, $12, $11, $10, $0e, $0d, $0c, $0b, $0a, $09, $08, $07
    .byte $07, $06, $05, $04, $04, $03, $03, $02, $02, $01, $01, $01, $00, $00, $00, $00
    .byte $00, $00, $00, $00, $00, $01, $01, $01, $02, $02, $03, $03, $04, $04, $05, $06
    .byte $07, $07, $08, $09, $0a, $0b, $0c, $0d, $0e, $10, $11, $12, $14, $15, $16, $18
    .byte $19, $1b, $1c, $1e, $1f, $21, $23, $24, $26, $28, $2a, $2c, $2d, $2f, $31, $33
    .byte $35, $37, $39, $3b, $3d, $3f, $41, $43, $45, $47, $49, $4b, $4e, $50, $52, $54

sprite_shapes:
sprite_shape_orb:
    .byte $00, $55, $00, $01, $aa, $40, $06, $fa, $90, $1b, $ea, $a4, $1b, $aa, $a4, $6a
    .byte $aa, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $be, $a9, $6a, $ff, $a9, $6a, $be
    .byte $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $aa, $a9
    .byte $1a, $aa, $a4, $1a, $96, $a4, $06, $55, $90, $01, $55, $40, $00, $55, $00, $00
sprite_shape_star:
    .byte $00, $14, $00, $00, $28, $00, $00, $6d, $00, $00, $6d, $00, $01, $aa, $40, $01
    .byte $be, $40, $06, $be, $90, $5a, $be, $a5, $6f, $ff, $f9, $6b, $ff, $e9, $6a, $ff
    .byte $a9, $6b, $ff, $e9, $6f, $ff, $f9, $5a, $be, $a5, $06, $be, $90, $01, $be, $40
    .byte $01, $aa, $40, $00, $69, $00, $00, $69, $00, $00, $28, $00, $00, $14, $00, $00
sprite_shape_gem:
    .byte $00, $55, $00, $01, $fe, $40, $07, $ea, $90, $1f, $aa, $a4, $7a, $be, $a9, $6a
    .byte $ff, $a9, $6a, $ff, $a9, $6a, $be, $a9, $6a, $aa, $a9, $5a, $aa, $a5, $1a, $aa
    .byte $a4, $1a, $aa, $a4, $06, $aa, $90, $06, $aa, $90, $01, $aa, $40, $01, $96, $40
    .byte $00, $69, $00, $00, $69, $00, $00, $28, $00, $00, $14, $00, $00, $14, $00, $00
sprite_shape_ship:
    .byte $00, $14, $00, $00, $7d, $00, $00, $7d, $00, $01, $be, $40, $01, $aa, $40, $06
    .byte $be, $90, $06, $be, $90, $1a, $aa, $a4, $1a, $be, $a4, $6a, $be, $a9, $6e, $aa
    .byte $b9, $6e, $aa, $b9, $6a, $aa, $a9, $5a, $aa, $a5, $16, $96, $94, $06, $96, $90
    .byte $01, $82, $40, $03, $41, $c0, $03, $00, $c0, $00, $00, $00, $00, $00, $00, $00

end_of_prog:
.assert end_of_prog <= SPRITE_DEST, error, "Program exceeds $2000 sprite RAM"
