; ============================================================================
; C64 Open Top & Bottom Border Demo with All 8 Sprites Moving in Both Borders
; Assembler: ca65 / ld65 (cc65 suite, c64-asm.cfg)
; Target:    Commodore 64 (PAL VIC-II)
;
; Technique:
;   1. 25-row mode ($D011 = $1B, RSEL=1) is active during the visible screen
;      (raster lines 51..250).
;   2. At raster line 249 ($F9) -- after 24-row bottom compare (247) and before
;      25-row bottom compare (251) -- irq_open_border clears RSEL ($D011=$13).
;      The VIC-II vertical border flip-flop is therefore NOT set at line 251.
;   3. At raster line 252 ($FC), irq_open_border restores RSEL ($D011=$1B).
;      Both the bottom border (lines 251..311) and top border (lines 0..50)
;      remain open until next frame's line 249.
;   4. Idle graphics byte $3FFF is set to $00 so opened borders show solid
;      background color ($D021 = black) against blue side borders ($D020).
;   5. Two raster IRQs reposition all 8 multicolor animated sprites per frame:
;      - irq_top (line 2):   places all 8 sprites in the opened top border
;                            (Y = 21..28 -> lines 21..48, above row 0 line 51).
;      - irq_mid (line 144): places all 8 sprites in the opened bottom border
;                            (Y = 251..255 -> lines 251..275, below row 24).
; ============================================================================

.setcpu "6502"

; Map ASCII 'A'..'Z' to C64 screen codes $01..$1A for text strings
.repeat 26, ch
    .charmap $41 + ch, $01 + ch
.endrepeat

; ----------------------------------------------------------------------------
; Hardware Register & Memory Constants
; ----------------------------------------------------------------------------
CPU_PORT        = $01
SCREEN_RAM      = $0400
SPRITE_PTRS     = $07F8
SPRITE_DEST     = $2000         ; 4 frames at $2000..$20FF (ptrs $80..$83)
IDLE_BYTE       = $3FFF         ; VIC idle graphics byte in Bank 0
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
    .byte "2061", $00           ; Address $080D in decimal + EOL
@basic_end:
    .word $0000                 ; End of BASIC program

; ----------------------------------------------------------------------------
; Zero Page Variables
; ----------------------------------------------------------------------------
.segment "ZEROPAGE"
phase_x:        .res 1
phase_y:        .res 1
anim_tick:      .res 1
frame_flag:     .res 1
color_tick:     .res 1
msb_tmp:        .res 1
spr_i:          .res 1
tmp_off:        .res 1
cur_px:         .res 1
cur_py:         .res 1
y_tbl_ptr:      .res 2

; ----------------------------------------------------------------------------
; Program Entry & Initialization
; ----------------------------------------------------------------------------
.segment "CODE"
start:
    .assert start = 2061, error, "start must be at $080D (2061)"

    sei

    ; Disable CIA1 & CIA2 timer interrupts and clear any pending flags
    lda #$7F
    sta CIA1_ICR
    sta CIA2_ICR
    lda CIA1_ICR
    lda CIA2_ICR

    ; Bank out BASIC and KERNAL ROMs; keep I/O at $D000-$DFFF and RAM vectors
    lda #$35
    sta CPU_PORT

    ; Point NMI vector directly to a safe RTI stub
    lda #<nmi_handler
    sta NMI_VEC
    lda #>nmi_handler
    sta NMI_VEC + 1

    ; Initialize zero page state
    lda #$00
    sta phase_x
    sta phase_y
    sta anim_tick
    sta frame_flag
    sta color_tick

    ; Select VIC Bank 0 ($0000-$3FFF) and standard screen $0400 / charset $1000
    lda CIA2_PORTA
    ora #$03
    sta CIA2_PORTA
    lda #$15
    sta VIC_MEMPTR

    ; Clear idle graphics byte so opened top & bottom borders are solid black
    lda #$00
    sta IDLE_BYTE

    ; Copy 4 multicolor sprite frames (256 bytes) to $2000-$20FF
    ldx #$00
@copy_sprites:
    lda sprite_frames, x
    sta SPRITE_DEST, x
    inx
    bne @copy_sprites

    ; Clear screen RAM ($0400-$07E7) and initialize color RAM ($D800-$DBE7)
    ldx #$00
@clear_screen:
    lda #$20
    sta SCREEN_RAM + $000, x
    sta SCREEN_RAM + $100, x
    sta SCREEN_RAM + $200, x
    cpx #$E8
    bcs @skip_tail_scr
    sta SCREEN_RAM + $300, x
@skip_tail_scr:
    lda #$0E                    ; Light blue default text color
    sta COLOR_RAM + $000, x
    sta COLOR_RAM + $100, x
    sta COLOR_RAM + $200, x
    cpx #$E8
    bcs @skip_tail_col
    sta COLOR_RAM + $300, x
@skip_tail_col:
    inx
    bne @clear_screen

    ; Draw horizontal bars on row 0, row 9, row 15, and row 24
    ; Row 0 & row 24 mark the standard 25-row screen boundary
    ldx #39
@draw_bars:
    lda #$40                    ; PETSCII horizontal line
    sta SCREEN_RAM + (0 * 40), x
    sta SCREEN_RAM + (9 * 40), x
    sta SCREEN_RAM + (15 * 40), x
    sta SCREEN_RAM + (24 * 40), x
    lda #$03                    ; Cyan outer boundary bars
    sta COLOR_RAM + (0 * 40), x
    sta COLOR_RAM + (24 * 40), x
    lda #$0E                    ; Light blue inner frame bars
    sta COLOR_RAM + (9 * 40), x
    sta COLOR_RAM + (15 * 40), x
    dex
    bpl @draw_bars

    ; Write centered demo text on rows 10, 12, and 13
    ldx #39
@draw_text:
    lda text_row10, x
    sta SCREEN_RAM + (10 * 40), x
    lda text_row12, x
    sta SCREEN_RAM + (12 * 40), x
    lda text_row13, x
    sta SCREEN_RAM + (13 * 40), x
    dex
    bpl @draw_text

    ; Set border/background colors: blue side borders, black bg/opened borders
    lda #$06
    sta VIC_BORDER_COL
    lda #$00
    sta VIC_BG_COL

    ; Configure 40-column mode and all 8 multicolor sprites
    lda #$C8
    sta VIC_CTRL2
    lda #$FF
    sta VIC_SPR_ENA
    sta VIC_SPR_MC
    lda #$00
    sta VIC_SPR_EXPY
    sta VIC_SPR_EXPX
    sta VIC_SPR_PRIO

    ; Shared multicolor registers: dark grey outline ($0B), white glint ($01)
    lda #$0B
    sta VIC_SPR_MC0
    lda #$01
    sta VIC_SPR_MC1

    ; Per-sprite primary colors & initial pointers
    ldx #$07
@init_spr_cols:
    lda sprite_palette, x
    sta VIC_SPR_COL0, x
    lda #SPR_BASE_PTR
    sta SPRITE_PTRS, x
    dex
    bpl @init_spr_cols

    ; Arm first raster IRQ at line $02 (top of frame)
    lda #$1B                    ; 25-row mode, DEN=1, YSCROLL=3, RST8=0
    sta VIC_CTRL1
    lda #$02
    sta VIC_RASTER
    lda #<irq_top
    sta IRQ_VEC
    lda #>irq_top
    sta IRQ_VEC + 1

    lda #$FF
    sta VIC_IRQ_STATUS          ; Acknowledge any pending VIC IRQ
    lda #$01
    sta VIC_IRQ_ENABLE          ; Enable raster IRQ

    cli

; ----------------------------------------------------------------------------
; Main Loop: Wait for Frame Tick and Animate Center Text Color Wash
; ----------------------------------------------------------------------------
main_loop:
    lda frame_flag
    beq main_loop
    lda #$00
    sta frame_flag

    inc color_tick
    ldx #39
@wash_cols:
    txa
    clc
    adc color_tick
    lsr a
    and #$0F
    tay
    lda wash_palette, y
    sta COLOR_RAM + (10 * 40), x
    sta COLOR_RAM + (12 * 40), x
    sta COLOR_RAM + (13 * 40), x
    dex
    bpl @wash_cols

    jmp main_loop

; ----------------------------------------------------------------------------
; NMI Stub
; ----------------------------------------------------------------------------
nmi_handler:
    rti

; ----------------------------------------------------------------------------
; Raster IRQ 1 (Line 2): Top-Border Sprite Pass
; Places all 8 sprites in the opened top border (Y = 21..28)
; ----------------------------------------------------------------------------
irq_top:
    pha
    txa
    pha
    tya
    pha

    ; Ensure 25-row mode and RST8=0
    lda #$1B
    sta VIC_CTRL1

    ; Advance animation counters once per frame
    inc phase_x
    lda phase_y
    clc
    adc #$03
    sta phase_y
    inc anim_tick
    lda #$01
    sta frame_flag

    ; Configure shared sprite updater for top border
    lda phase_x
    sta cur_px
    lda phase_y
    sta cur_py
    lda #<sin_y_top
    sta y_tbl_ptr
    lda #>sin_y_top
    sta y_tbl_ptr + 1
    jsr update_sprites

    ; Chain next IRQ at line 144 ($90)
    lda #<irq_mid
    sta IRQ_VEC
    lda #>irq_mid
    sta IRQ_VEC + 1
    lda #$90
    sta VIC_RASTER
    lda #$01
    sta VIC_IRQ_STATUS

    pla
    tay
    pla
    tax
    pla
    rti

; ----------------------------------------------------------------------------
; Raster IRQ 2 (Line 144): Bottom-Border Sprite Pass
; Repositions all 8 sprites into the opened bottom border (Y = 251..255)
; using counter-flowing phase so the bottom wave moves opposite to the top.
; ----------------------------------------------------------------------------
irq_mid:
    pha
    txa
    pha
    tya
    pha

    lda #$00
    sec
    sbc phase_x
    sta cur_px
    lda #$00
    sec
    sbc phase_y
    sta cur_py
    lda #<sin_y_bot
    sta y_tbl_ptr
    lda #>sin_y_bot
    sta y_tbl_ptr + 1
    jsr update_sprites

    ; Chain next IRQ at line 249 ($F9) to open top & bottom borders
    lda #<irq_open_border
    sta IRQ_VEC
    lda #>irq_open_border
    sta IRQ_VEC + 1
    lda #$F9
    sta VIC_RASTER
    lda #$01
    sta VIC_IRQ_STATUS

    pla
    tay
    pla
    tax
    pla
    rti

; ----------------------------------------------------------------------------
; Raster IRQ 3 (Line 249): Open Vertical Borders (RSEL Toggle Trick)
; ----------------------------------------------------------------------------
irq_open_border:
    pha
    txa
    pha
    tya
    pha

    ; Line 247 has already passed -> switch to 24-row mode (RSEL=0) so the
    ; VIC-II misses the line 251 vertical border trigger.
    lda #$13
    sta VIC_CTRL1

    ; Wait until raster reaches line 252 ($FC), safely past line 251
@wait_line_252:
    lda VIC_RASTER
    cmp #$FC
    bcc @wait_line_252

    ; Restore 25-row mode (RSEL=1); vertical border stays open across bottom,
    ; VBLANK, and top border until next frame's line 249.
    lda #$1B
    sta VIC_CTRL1

    ; Chain back to irq_top at line $02
    lda #<irq_top
    sta IRQ_VEC
    lda #>irq_top
    sta IRQ_VEC + 1
    lda #$02
    sta VIC_RASTER
    lda #$01
    sta VIC_IRQ_STATUS

    pla
    tay
    pla
    tax
    pla
    rti

; ----------------------------------------------------------------------------
; Shared Helper: Update X, Y, MSB ($D010), and Shape Pointer for All 8 Sprites
; Inputs: cur_px, cur_py, y_tbl_ptr -> 256-byte Y table
; ----------------------------------------------------------------------------
update_sprites:
    lda #$00
    sta msb_tmp
    lda #$07
    sta spr_i
    ldx #$0E                    ; VIC sprite register offset (14, 12, ..., 0)
@spr_loop:
    lda spr_i
    asl a
    asl a
    asl a
    asl a
    asl a                       ; A = spr_i * 32
    sta tmp_off

    clc
    adc cur_px
    tay
    lda sin_x, y
    clc
    adc #44                     ; Visible X range: 44..299 ($02C..$12B)
    sta VIC_SPR_X, x
    rol msb_tmp                 ; Shift carry (bit 8) into msb_tmp

    lda tmp_off
    clc
    adc cur_py
    tay
    lda (y_tbl_ptr), y
    sta VIC_SPR_Y, x

    ; Animated frame index: $80 + (((anim_tick >> 3) + spr_i) & 3)
    lda anim_tick
    lsr a
    lsr a
    lsr a
    clc
    adc spr_i
    and #$03
    clc
    adc #SPR_BASE_PTR
    ldy spr_i
    sta SPRITE_PTRS, y

    dex
    dex
    dec spr_i
    bpl @spr_loop

    lda msb_tmp
    sta VIC_SPR_X_MSB
    rts

; ----------------------------------------------------------------------------
; Read-Only Data: Palettes, Text, Sine Tables, and 4 Multicolor Sprite Frames
; ----------------------------------------------------------------------------
.segment "RODATA"

sprite_palette:
    .byte $0A, $08, $07, $0D, $03, $0E, $04, $02

wash_palette:
    .byte $06, $0E, $03, $0D, $01, $0D, $03, $0E
    .byte $06, $04, $0A, $07, $01, $07, $0A, $04

text_row10:
    .byte "      C64 OPEN BORDER SPRITE DEMO       "
text_row12:
    .byte "     TOP & BOTTOM BORDERS DISABLED      "
text_row13:
    .byte "    ALL 8 SPRITES IN BOTH BORDERS!      "

.assert (text_row12 - text_row10) = 40, error, "text_row10 must be 40 chars"
.assert (text_row13 - text_row12) = 40, error, "text_row12 must be 40 chars"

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

sin_y_top:
    .byte $18, $19, $19, $19, $19, $19, $19, $19, $19, $19, $19, $19, $1a, $1a, $1a, $1a
    .byte $1a, $1a, $1a, $1a, $1a, $1a, $1a, $1a, $1a, $1b, $1b, $1b, $1b, $1b, $1b, $1b
    .byte $1b, $1b, $1b, $1b, $1b, $1b, $1b, $1b, $1b, $1b, $1c, $1c, $1c, $1c, $1c, $1c
    .byte $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c
    .byte $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1c
    .byte $1c, $1c, $1c, $1c, $1c, $1c, $1c, $1b, $1b, $1b, $1b, $1b, $1b, $1b, $1b, $1b
    .byte $1b, $1b, $1b, $1b, $1b, $1b, $1b, $1b, $1a, $1a, $1a, $1a, $1a, $1a, $1a, $1a
    .byte $1a, $1a, $1a, $1a, $1a, $19, $19, $19, $19, $19, $19, $19, $19, $19, $19, $19
    .byte $18, $18, $18, $18, $18, $18, $18, $18, $18, $18, $18, $18, $17, $17, $17, $17
    .byte $17, $17, $17, $17, $17, $17, $17, $17, $17, $16, $16, $16, $16, $16, $16, $16
    .byte $16, $16, $16, $16, $16, $16, $16, $16, $16, $16, $15, $15, $15, $15, $15, $15
    .byte $15, $15, $15, $15, $15, $15, $15, $15, $15, $15, $15, $15, $15, $15, $15, $15
    .byte $15, $15, $15, $15, $15, $15, $15, $15, $15, $15, $15, $15, $15, $15, $15, $15
    .byte $15, $15, $15, $15, $15, $15, $15, $16, $16, $16, $16, $16, $16, $16, $16, $16
    .byte $16, $16, $16, $16, $16, $16, $16, $16, $17, $17, $17, $17, $17, $17, $17, $17
    .byte $17, $17, $17, $17, $17, $18, $18, $18, $18, $18, $18, $18, $18, $18, $18, $18

sin_y_bot:
    .byte $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fe, $fe, $fe, $fe, $fe
    .byte $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe
    .byte $fe, $fe, $fe, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff
    .byte $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff
    .byte $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff
    .byte $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $ff, $fe, $fe
    .byte $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe, $fe
    .byte $fe, $fe, $fe, $fe, $fe, $fe, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd
    .byte $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fc, $fc, $fc, $fc, $fc
    .byte $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc
    .byte $fc, $fc, $fc, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb
    .byte $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb
    .byte $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb
    .byte $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fb, $fc, $fc
    .byte $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc, $fc
    .byte $fc, $fc, $fc, $fc, $fc, $fc, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd, $fd

sprite_frames:
sprite_frame_0:
    .byte $00, $55, $00, $01, $aa, $40, $06, $fa, $90, $1b, $ea, $a4, $1b, $aa, $a4, $6e
    .byte $aa, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $be, $a9, $6a, $ff
    .byte $a9, $6a, $be, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $aa, $a9
    .byte $1a, $aa, $a4, $1a, $55, $a4, $05, $55, $50, $01, $55, $40, $00, $55, $00, $00
sprite_frame_1:
    .byte $00, $55, $00, $01, $aa, $40, $06, $af, $90, $1a, $ab, $e4, $1a, $aa, $e4, $6a
    .byte $aa, $b9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $ba, $a9, $6a, $be, $a9, $6a, $be
    .byte $a9, $6a, $be, $a9, $6a, $ae, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $aa, $a9
    .byte $1a, $aa, $a4, $1a, $55, $a4, $05, $55, $50, $01, $55, $40, $00, $55, $00, $00
sprite_frame_2:
    .byte $00, $55, $00, $01, $aa, $40, $06, $aa, $90, $1a, $aa, $a4, $1a, $aa, $a4, $6a
    .byte $aa, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $be, $a9, $6a, $ff
    .byte $a9, $6a, $be, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $aa, $b9
    .byte $1a, $aa, $e4, $1a, $57, $e4, $05, $5f, $50, $01, $55, $40, $00, $55, $00, $00
sprite_frame_3:
    .byte $00, $55, $00, $01, $aa, $40, $06, $aa, $90, $1a, $aa, $a4, $1a, $aa, $a4, $6a
    .byte $aa, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6a, $ba, $a9, $6a, $be, $a9, $6a, $be
    .byte $a9, $6a, $be, $a9, $6a, $ae, $a9, $6a, $aa, $a9, $6a, $aa, $a9, $6e, $aa, $a9
    .byte $1b, $aa, $a4, $1b, $d5, $a4, $05, $f5, $50, $01, $55, $40, $00, $55, $00, $00

end_of_prog:
.assert end_of_prog <= SPRITE_DEST, error, "Program exceeds $2000 sprite RAM"
