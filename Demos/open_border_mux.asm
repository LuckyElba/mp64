; ============================================================================
; C64 Open Top & Side Borders + 16-Sprite Multiplexer Demo
; Assembler: ca65 / ld65 (cc65 suite, c64-asm.cfg)
; Target:    Commodore 64 (PAL VIC-II)
;
; Features:
;   - Top border opened via RSEL toggle at lines 249..252 ($D011 = $03 -> $0B).
;   - DEN=0 eliminates badlines across lines 48..247 while sprites remain active.
;   - Both left & right side borders opened across lines 19..241 via a
;     generated 64-byte-aligned speedcode kernel ($4000..$77BF) phase-locked
;     to CIA1 Timer A (period = 63 cycles) and stabilized with a 0-cycle
;     double-IRQ stabilizer + DEC $D016 / STA $D016 at cycle 56.
;   - Idle graphics byte $3FFF = $00 renders opened borders as solid black
;     ($D021 = $00), contrasting against blue side borders ($D020 = $06)
;     that reappear below line 242.
;   - 16 multicolor sprites move freely across the opened top border (Y=21..210)
;     and through BOTH opened left (X=4..23) and right (X=344..375) borders.
;   - Bidirectional >8-per-line flicker scheduler cleanly flashes overflowing
;     sprites across consecutive frames while keeping others solid at 50 Hz.
;   - Press SPACEBAR to toggle Free Roam vs 16-On-One-Line horizontal test.
; ============================================================================

.setcpu "6502"

; ----------------------------------------------------------------------------
; Constants & Hardware Registers
; ----------------------------------------------------------------------------
NUM_SPRITES     = 16
MIN_Y_GAP       = 69            ; 21px sprite + 48 lines (>= 40 single-slot writes)
IRQ_STAB_LINE   = 15            ; One-time startup double-IRQ stabilizer line (sprites off)
KERNEL_START_Y  = 48            ; First line of speedcode kernel (no line 48 badline)
KERNEL_LINES    = 162           ; Lines 48..209 (L = 0..161)
DEN_PATCH_LINE  = 1             ; Line 49 (49 - 48): append LDA #$1B / STA $D011
KERNEL_BASE_HI  = $40           ; Generated kernel at $4000..$687F
TEST_LINE_Y     = 120           ; Y for SPACE 16-on-one-line test
TIMER_START_VAL = 15            ; Exact CIA1 Timer A phase opening all 504px side borders

CPU_PORT        = $01
SPRITE_PTRS     = $07F8
SPRITE_DEST     = $2000         ; 4 sprite shapes at $2000..$20FF (ptrs $80..$83)
IDLE_BYTE       = $3FFF         ; VIC idle graphics byte in Bank 0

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
CIA1_TA_LO      = $DC04
CIA1_TA_HI      = $DC05
CIA1_ICR        = $DC0D
CIA1_CRA        = $DC0E
CIA2_PORTA      = $DD00
CIA2_ICR        = $DD0D

NMI_VEC         = $FFFA
IRQ_VEC         = $FFFE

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
; Zero Page Variables
; ----------------------------------------------------------------------------
.segment "ZEROPAGE"
flicker_dir:    .res 1
disp_count:     .res 1
rev_count:      .res 1
cur_msb:        .res 1
shadow_msb:     .res 1
sort_key:       .res 1
sort_key_y:     .res 1
sort_j:         .res 1
tmp_spr:        .res 1
tmp_y:          .res 1
test_mode:      .res 1
space_prev:     .res 1

gen_ptr:        .res 2
gen_next_lo:    .res 1
gen_next_hi:    .res 1
gen_line:       .res 1

patch_ptr:      .res 2
patch_line:     .res 1
dirty_spr_cnt:  .res 1
cur_h_slot:     .res 1
cur_h_2:        .res 1
cur_k:          .res 1
tmp_x:          .res 1

slot_y:         .res 8
sorted_idx:     .res NUM_SPRITES
sorted_y:       .res NUM_SPRITES
disp_idx:       .res NUM_SPRITES
rev_idx:        .res NUM_SPRITES

spr_x_lo:       .res NUM_SPRITES
spr_x_hi:       .res NUM_SPRITES
spr_y:          .res NUM_SPRITES
spr_xp:         .res NUM_SPRITES
spr_yp:         .res NUM_SPRITES

; ----------------------------------------------------------------------------
; Program Entry & Initialization
; ----------------------------------------------------------------------------
.segment "CODE"
start:
    .assert start = 2061, error, "start must be at $080D (2061)"

    sei

    ; Disable CIA1/CIA2 interrupts and clear pending flags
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

    ; Set idle graphics byte $3FFF = $00 so opened borders are solid black
    lda #$00
    sta IDLE_BYTE

    ; Copy 4 multicolor sprite shapes (256 bytes) to $2000-$20FF
    ldx #$00
@copy_sprites:
    lda sprite_shapes, x
    sta SPRITE_DEST, x
    inx
    bne @copy_sprites

    ; Configure VIC-II colors & sprite attributes
    lda #$06                    ; Blue side borders below line 242
    sta VIC_BORDER_COL
    lda #$00                    ; Black background & opened top/side borders
    sta VIC_BG_COL
    lda #$C8                    ; 40 columns
    sta VIC_CTRL2
    lda #$00
    sta VIC_SPR_EXPY
    sta VIC_SPR_EXPX
    sta VIC_SPR_PRIO
    lda #$FF
    sta VIC_SPR_MC              ; All 8 hardware sprites multicolor
    lda #$0B                    ; Multicolor 0: dark grey outline
    sta VIC_SPR_MC0
    lda #$01                    ; Multicolor 1: white specular highlight
    sta VIC_SPR_MC1

    ; Initialize zero page state & 16 logical sprites
    lda #$00
    sta flicker_dir
    sta test_mode
    sta space_prev
    sta dirty_spr_cnt

    ldx #(NUM_SPRITES - 1)
@init_spr:
    txa
    sta sorted_idx, x
    lda init_xp, x
    sta spr_xp, x
    lda init_yp, x
    sta spr_yp, x
    dex
    bpl @init_spr

    ; Generate 192-line speedcode kernel at $4000..$6FFF
    jsr generate_kernel

    ; Compute initial frame display list
    jsr update_motion
    jsr sort_sprites
    jsr build_display_list

    ; Keep all sprites disabled while locking CIA1 Timer A once at line 15
    lda #$00
    sta VIC_SPR_ENA
    lda #$1B                    ; DEN=1, RSEL=1 (RST8=0)
    sta VIC_CTRL1
@init_wait_rst8_0:
    bit VIC_CTRL1
    bmi @init_wait_rst8_0       ; Wait until RST8 == 0 (raster < 256)
@init_wait_lt12:
    lda VIC_RASTER
    cmp #12
    bcs @init_wait_lt12         ; Ensure raster < 12 before arming line 15

    lda #<irq_stab1
    sta IRQ_VEC
    lda #>irq_stab1
    sta IRQ_VEC + 1
    lda #IRQ_STAB_LINE
    sta VIC_RASTER
    lda #$FF
    sta VIC_IRQ_STATUS
    lda #$01
    sta VIC_IRQ_ENABLE

    cli

idle_wait:
    jmp idle_wait

init_after_lock:
    ; Raster is now line 18 with DEN=1, RSEL=1; wait past line 51 so VertBorder clears
@init_wait_100:
    lda VIC_RASTER
    cmp #100
    bcc @init_wait_100          ; Safely past line 51 with VertBorder=false

    ; Perform first top/bottom border open at lines 249..252, switching to DEN=0
@init_wait_249:
    lda VIC_RASTER
    cmp #249
    bcc @init_wait_249
    lda #$13                    ; DEN=1, RSEL=0
    sta VIC_CTRL1
@init_wait_252:
    lda VIC_RASTER
    cmp #252
    bcc @init_wait_252
    lda #$0B                    ; DEN=0, RSEL=1 (line 49->50 restores DEN=1)
    sta VIC_CTRL1

    jsr load_initial_sprites
    jsr schedule_speedcode_writes
    jmp wait_for_kernel

; ----------------------------------------------------------------------------
; NMI Stub
; ----------------------------------------------------------------------------
nmi_handler:
    rti

; ----------------------------------------------------------------------------
; Double-IRQ 0-Cycle Stabilizer + Timer A Phase Lock + Speedcode Entry
; ----------------------------------------------------------------------------
irq_stab1:
    lda #<irq_stab2
    sta IRQ_VEC
    lda #>irq_stab2
    sta IRQ_VEC + 1
    inc VIC_RASTER              ; Trigger irq_stab2 on line 14
    lda #$01
    sta VIC_IRQ_STATUS
    tsx                         ; Save stack pointer to discard irq_stab1 frame
    cli
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    jmp idle_wait

irq_stab2:
    txs                         ; Discard irq_stab1 return frame

    ; Wait until cycle 59/60 of line 14 so lda/cmp VIC_RASTER straddles line 15
    ldx #$07                    ; 2 cyc
@stab_delay:
    dex                         ; 2 cyc
    bne @stab_delay             ; 3 cyc (7*5 - 1 = 34 + 2 = 36 cyc)
    nop
    nop
    nop
    nop

    lda VIC_RASTER              ; Cycle 59 (early) or 60 (late) on line 14
    cmp VIC_RASTER              ; Cycle 63 (early -> eq) or 1 of line 15 (late -> ne)
@stab_beq:
    beq @stab_synced            ; +3 if early, +2 if late -> 0-cycle jitter at cyc 3!
@stab_synced:
    .assert >@stab_beq = >@stab_synced, error, "stab_beq must not cross page"

    ; Phase-lock CIA1 Timer A at exact 0-jitter cycle on line 15
    lda #TIMER_START_VAL
    sta CIA1_TA_LO
    lda #$00
    sta CIA1_TA_HI
    lda #$11                    ; Load latch & start continuous countdown
    sta CIA1_CRA
    lda #62                     ; Set reload period = 63 cycles (1 PAL scanline)
    sta CIA1_TA_LO

    ; Timer A is now permanently phase-locked; disable raster IRQs cleanly
    sei
    lda #$00
    sta VIC_IRQ_ENABLE
    lda #$FF
    sta VIC_IRQ_STATUS
    ldx #$FF
    txs
    jmp init_after_lock

; ----------------------------------------------------------------------------
; End of Speedcode Kernel (Line 210): Run Frame Logic, Open Top Border, Patch
; ----------------------------------------------------------------------------
kernel_done:
    ; Reset CPU stack cleanly and run Window 1 (lines 210..248) before @wait_249
    ldx #$FF
    txs
    jsr poll_keyboard
    jsr update_motion
    jsr restore_dirty_slots

    ; Side borders close naturally at line 210 ($D016 = $C8).
    ; Open top/bottom border via RSEL toggle across lines 249..252.
@wait_249:
    lda VIC_RASTER
    cmp #249
    bcc @wait_249
    lda #$13                    ; DEN=1, RSEL=0
    sta VIC_CTRL1

@wait_252:
    lda VIC_RASTER
    cmp #252
    bcc @wait_252
    lda #$0B                    ; DEN=0, RSEL=1 (line 49->50 restores DEN=1)
    sta VIC_CTRL1

    ; Window 2 (lines 252..47): sort, build display list, load sprites 0..7, patch mux
    jsr sort_sprites
    jsr build_display_list
    jsr load_initial_sprites
    jsr schedule_speedcode_writes

wait_for_kernel:
@wait_rst8_0:
    bit VIC_CTRL1               ; Wait until raster wraps below 256 (RST8 == 0)
    bmi @wait_rst8_0
@wait_kernel:
    lda VIC_RASTER
    cmp #KERNEL_START_Y         ; Wait for line 48
    bcc @wait_kernel
    jmp KERNEL_BASE_HI * 256    ; Enter speedcode kernel at $4000

; ----------------------------------------------------------------------------
; Generate 220-Line 64-Byte-Aligned Speedcode Kernel at $4000..$76FF
; Each block at BASE = $4000 + L * 64 (49 bytes used, 15 bytes padding):
;   +0..+4   Write Slot: JMP base+5, NOP, NOP  (patchable to LDA #v / STA abs)
;   +5..+19  Timer A resync (LDA $DC04, LSR, BCS *+2, TAX, LDA sled,X, STA, BPL)
;   +20..+37 18 NOPs
;   +38..+45 LDA #$C8 / DEC $D016 / STA $D016   (side-border opener at cycle 56)
;   +46..+48 JMP next_block (or JMP kernel_done on last line)
; Permanently patches block DEN_ON_LINE (line 50) slot to LDA #$1B / STA $D011.
; ----------------------------------------------------------------------------
generate_kernel:
    lda #$00
    sta gen_ptr
    sta gen_line
    lda #KERNEL_BASE_HI
    sta gen_ptr + 1

@gen_loop:
    ; Compute next block address (gen_ptr + 64)
    lda gen_ptr
    clc
    adc #$40
    sta gen_next_lo
    lda gen_ptr + 1
    adc #$00
    sta gen_next_hi

    ; Copy 49-byte template into current 64-byte block
    ldy #48
@copy_tpl:
    lda kernel_template, y
    sta (gen_ptr), y
    dey
    bpl @copy_tpl

    ; Patch STA target of BPL operand at base + 19
    lda gen_ptr
    clc
    adc #19
    ldy #16
    sta (gen_ptr), y
    iny
    lda gen_ptr + 1
    sta (gen_ptr), y

    ; Patch trailing JMP target (next block or kernel_done on last line)
    lda gen_line
    cmp #(KERNEL_LINES - 1)
    beq @last_line
    ldy #47
    lda gen_next_lo
    sta (gen_ptr), y
    iny
    lda gen_next_hi
    sta (gen_ptr), y
    jmp @advance_gen

@last_line:
    ldy #47
    lda #<kernel_done
    sta (gen_ptr), y
    iny
    lda #>kernel_done
    sta (gen_ptr), y

@advance_gen:
    lda gen_next_lo
    sta gen_ptr
    lda gen_next_hi
    sta gen_ptr + 1
    inc gen_line
    lda gen_line
    cmp #KERNEL_LINES
    bcc @gen_loop

    ; Permanently append LDA #$1B / STA $D011 after line 49 STA $D016 (+46..+53)
    ; Block 29 (line 49) ends at +46; next block (L = 30, line 50) is +64 bytes ahead
    DEN_BLOCK = (KERNEL_BASE_HI << 8) + (DEN_PATCH_LINE * 64)
    DEN_NEXT  = (KERNEL_BASE_HI << 8) + ((DEN_PATCH_LINE + 1) * 64)
    lda #$A9
    sta DEN_BLOCK + 46
    lda #$1B
    sta DEN_BLOCK + 47
    lda #$8D
    sta DEN_BLOCK + 48
    lda #<VIC_CTRL1
    sta DEN_BLOCK + 49
    lda #>VIC_CTRL1
    sta DEN_BLOCK + 50
    lda #$4C
    sta DEN_BLOCK + 51
    lda #<DEN_NEXT
    sta DEN_BLOCK + 52
    lda #>DEN_NEXT
    sta DEN_BLOCK + 53
    rts

; ----------------------------------------------------------------------------
; Load First <= 8 Multiplexed Sprites into VIC-II Registers & Sync shadow_msb
; ----------------------------------------------------------------------------
load_initial_sprites:
    lda #$00
    sta cur_msb
    lda disp_count
    cmp #$09
    bcc @have_n
    lda #$08
@have_n:
    tax
    lda enable_mask_tbl, x
    sta VIC_SPR_ENA
    beq @top_done

    ldy #$00
@top_load:
    ldx disp_idx, y
    lda spr_col, x
    sta VIC_SPR_COL0, y
    lda spr_ptr_tbl, x
    sta SPRITE_PTRS, y
    lda spr_x_hi, x
    beq @no_top_msb
    lda cur_msb
    ora bit_set_tbl, y
    sta cur_msb
@no_top_msb:
    lda spr_x_lo, x
    sta tmp_x
    lda spr_y, x
    sta tmp_y

    tya
    asl a
    tax
    lda tmp_x
    sta VIC_SPR_X, x
    lda tmp_y
    sta VIC_SPR_Y, x

    iny
    cpy disp_count
    bcs @top_done
    cpy #$08
    bcc @top_load
@top_done:
    lda cur_msb
    sta VIC_SPR_X_MSB
    sta shadow_msb
    rts

; Advance patch_ptr by 64 bytes and restore VIC slot +3 -> $2F (Y must be #$03)
.macro RESTORE_NEXT_VIC
    .local @no_carry
    lda patch_ptr
    clc
    adc #$40
    sta patch_ptr
    bcc @no_carry
    inc patch_ptr + 1
@no_carry:
    lda #$2F
    sta (patch_ptr), y
.endmacro

; ----------------------------------------------------------------------------
; Restore Previously Patched Multiplexer Blocks in Window 1 (Lines 212..248)
; ----------------------------------------------------------------------------
restore_dirty_slots:
    ldx dirty_spr_cnt
    beq @rst_done
    dex
@rst_spr_loop:
    lda dirty_spr_lo, x
    sta patch_ptr
    lda dirty_spr_hi, x
    sta patch_ptr + 1

    ; Slot 0 (PTR): restore +3 -> $2F, +4 -> $D0
    ldy #$03
    lda #$2F
    sta (patch_ptr), y
    iny
    lda #$D0
    sta (patch_ptr), y

    ; Slots 1..4 (VIC): restore +3 -> $2F
    ldy #$03
    RESTORE_NEXT_VIC
    RESTORE_NEXT_VIC
    RESTORE_NEXT_VIC
    RESTORE_NEXT_VIC

    dex
    bpl @rst_spr_loop
    lda #$00
    sta dirty_spr_cnt
@rst_done:
    rts

; Emit one $D0xx speedcode write in Slot A (value from tbl,x; reg_lo in A; keeps X intact)
.macro EMIT_VIC_SLOT_X tbl
    .local @no_carry
    ldy #$03
    sta (patch_ptr), y          ; Write VIC register low byte at +3
    lda tbl, x
    ldy #$01
    sta (patch_ptr), y          ; Write immediate value at +1
    lda patch_ptr
    clc
    adc #$40
    sta patch_ptr
    bcc @no_carry
    inc patch_ptr + 1
@no_carry:
.endmacro

; Emit one $D0xx speedcode write in Slot A (value from ZP; reg_lo in A; keeps X intact)
.macro EMIT_VIC_SLOT_ZP val_zp
    .local @no_carry
    ldy #$03
    sta (patch_ptr), y          ; Write VIC register low byte at +3
    lda val_zp
    ldy #$01
    sta (patch_ptr), y          ; Write immediate value at +1
    lda patch_ptr
    clc
    adc #$40
    sta patch_ptr
    bcc @no_carry
    inc patch_ptr + 1
@no_carry:
.endmacro

; ----------------------------------------------------------------------------
; Schedule Multiplexed Writes (Sprites 8..15) in Window 2 (Lines 252..14)
; ----------------------------------------------------------------------------
schedule_speedcode_writes:
    lda disp_count
    cmp #$09
    bcs @start_sched
    rts

@start_sched:
    lda #$00
    sta patch_line
    sta patch_ptr
    lda #KERNEL_BASE_HI
    sta patch_ptr + 1
    lda #$08
    sta cur_k

@sched_spr_loop:
    ldy cur_k
    ; Earliest safe kernel line = max(0, spr_y[disp_idx[k - 8]] + 22 - KERNEL_START_Y)
    ldx disp_idx - 8, y
    lda spr_y, x
    sec
    sbc #(KERNEL_START_Y - 22)
    bcc @ptr_ready
    cmp patch_line
    bcc @ptr_ready
    beq @ptr_ready
    sta patch_line
    lsr a
    lsr a
    clc
    adc #KERNEL_BASE_HI
    sta patch_ptr + 1
    lda patch_line
    and #$03
    tax
    lda quad_lo, x
    sta patch_ptr
@ptr_ready:
    ; Record block base of 5 consecutive slots for Window 1 restore
    ldx dirty_spr_cnt
    lda patch_ptr
    sta dirty_spr_lo, x
    lda patch_ptr + 1
    sta dirty_spr_hi, x
    inc dirty_spr_cnt

    ldy cur_k
    ldx disp_idx, y
    stx tmp_spr
    lda spr_x_hi, x
    sta tmp_x

    tya
    and #$07
    tax
    stx cur_h_slot
    asl a
    sta cur_h_2
    lda shadow_msb
    and bit_clr_tbl, x
    ldy tmp_x
    beq @msb_clr
    ora bit_set_tbl, x
@msb_clr:
    sta shadow_msb

    ; Keep X = disp_idx[cur_k] untouched across Slots 1..5
    ldx tmp_spr

    ; 1. Write sprite shape pointer: SPRITE_PTRS + h ($07F8 + h)
    lda #<SPRITE_PTRS
    clc
    adc cur_h_slot
    ldy #$03
    sta (patch_ptr), y
    lda #$07
    iny
    sta (patch_ptr), y
    lda spr_ptr_tbl, x
    ldy #$01
    sta (patch_ptr), y

    lda patch_ptr
    clc
    adc #$40
    sta patch_ptr
    bcc @ptr_no_c
    inc patch_ptr + 1
@ptr_no_c:

    ; 2..5. Write VIC Color, X-lo, X-MSB, and Y (commits sprite activation)
    lda cur_h_slot
    clc
    adc #<VIC_SPR_COL0
    EMIT_VIC_SLOT_X spr_col

    lda cur_h_2
    EMIT_VIC_SLOT_X spr_x_lo

    lda #<VIC_SPR_X_MSB
    EMIT_VIC_SLOT_ZP shadow_msb

    lda cur_h_2
    ora #$01
    EMIT_VIC_SLOT_X spr_y

    lda patch_line
    clc
    adc #$05
    sta patch_line

    inc cur_k
    lda cur_k
    cmp disp_count
    bcs @sched_done
    jmp @sched_spr_loop
@sched_done:
    rts

; ----------------------------------------------------------------------------
; Poll SPACEBAR (CIA1 Row 7, Col 4) to Toggle Free Roam / 16-On-One-Line
; ----------------------------------------------------------------------------
poll_keyboard:
    lda #$7F
    sta CIA1_PORTA
    lda CIA1_PORTB
    and #$10
    bne @released

    lda space_prev
    bne @kb_done
    lda #$01
    sta space_prev
    lda test_mode
    eor #$01
    sta test_mode
    rts

@released:
    lda #$00
    sta space_prev
@kb_done:
    rts

; ----------------------------------------------------------------------------
; Update 16 Logical Sprite Positions (X = 4..352, Y = 21..210 or 120)
; ----------------------------------------------------------------------------
update_motion:
    lda test_mode
    bne @mot_flat_init
    ldx #(NUM_SPRITES - 1)
@mot_loop:
    lda spr_xp, x
    clc
    adc spr_x_spd, x
    sta spr_xp, x
    tay
    lda sin_x_lo, y
    sta spr_x_lo, x
    lda sin_x_hi, y
    sta spr_x_hi, x

    lda spr_yp, x
    clc
    adc spr_y_spd, x
    sta spr_yp, x
    tay
    lda sin_y170, y
    clc
    adc #19                     ; Y = 19..189 (top border starts at Y=19, bottom <= 209)
    sta spr_y, x
    dex
    bpl @mot_loop
    rts

@mot_flat_init:
    ldx #(NUM_SPRITES - 1)
@mot_flat_loop:
    lda spr_xp, x
    clc
    adc spr_x_spd, x
    sta spr_xp, x
    tay
    lda sin_x_lo, y
    sta spr_x_lo, x
    lda sin_x_hi, y
    sta spr_x_hi, x

    lda spr_yp, x
    clc
    adc spr_y_spd, x
    sta spr_yp, x
    lda #TEST_LINE_Y
    sta spr_y, x
    dex
    bpl @mot_flat_loop
    rts

; ----------------------------------------------------------------------------
; Stable In-Place Insertion Sort of sorted_idx / sorted_y[0..15]
; ----------------------------------------------------------------------------
sort_sprites:
    ldx #(NUM_SPRITES - 1)
@fill_sy:
    ldy sorted_idx, x
    lda spr_y, y
    sta sorted_y, x
    dex
    bpl @fill_sy

    ldy #$01
@outer:
    lda sorted_idx, y
    sta sort_key
    lda sorted_y, y
    sta sort_key_y

    tya
    tax
@inner:
    lda sorted_y - 1, x
    cmp sort_key_y
    bcc @insert
    beq @insert
    sta sorted_y, x
    lda sorted_idx - 1, x
    sta sorted_idx, x
    dex
    bne @inner
@insert:
    lda sort_key_y
    sta sorted_y, x
    lda sort_key
    sta sorted_idx, x
    iny
    cpy #NUM_SPRITES
    bcc @outer
    rts

; ----------------------------------------------------------------------------
; Bidirectional Greedy Display List Builder (MIN_Y_GAP = 62)
; ----------------------------------------------------------------------------
build_display_list:
    inc flicker_dir
    lda flicker_dir
    and #$01
    bne @odd_pass

    ; --- Even Frame: Forward Pass ---
    lda #$00
    ldx #$07
@clr_even:
    sta slot_y, x
    dex
    bpl @clr_even

    sta disp_count
    ldy #$00
@even_loop:
    lda sorted_y, y
    sta tmp_y

    lda disp_count
    cmp #$08
    bcc @even_accept
    and #$07
    tax
    lda tmp_y
    cmp slot_y, x
    bcc @even_skip
@even_accept:
    ldx disp_count
    lda sorted_idx, y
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
    rts

    ; --- Odd Frame: Backward Pass Then Reverse ---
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
    lda sorted_y, y
    sta tmp_y

    lda rev_count
    cmp #$08
    bcc @odd_accept
    and #$07
    tax
    lda tmp_y
    clc
    adc #(MIN_Y_GAP - 1)
    cmp slot_y, x
    bcs @odd_skip
@odd_accept:
    ldx rev_count
    lda sorted_idx, y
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

    ldx rev_count
    stx disp_count
    beq @build_done
    dex
    ldy #$00
@rev_copy:
    lda rev_idx, x
    sta disp_idx, y
    iny
    dex
    bpl @rev_copy
@build_done:
    rts

; ----------------------------------------------------------------------------
; Read-Only Data & Templates
; ----------------------------------------------------------------------------
.segment "RODATA"

; 49-byte 1-slot speedcode block template
kernel_template:
    ; +0..+4: Write Slot (default LDA #$00 / STA $D02F, constant 6 cyc)
    .byte $A9, $00, $8D, $2F, $D0
    ; +5..+19: Timer A exact cycle resync
    .byte $AD, <CIA1_TA_LO, >CIA1_TA_LO   ; +5:  LDA $DC04
    .byte $4A                             ; +8:  LSR A
    .byte $B0, $00                        ; +9:  BCS *+2
    .byte $AA                             ; +11: TAX
    .byte $BD, <sled_off, >sled_off       ; +12: LDA sled_off, X
    .byte $8D, $00, $00                   ; +15: STA base+19
    .byte $10, $00                        ; +18: BPL base+20+offset
    ; +20..+37: 18 NOP sled
    .byte $EA, $EA, $EA, $EA, $EA, $EA, $EA, $EA, $EA
    .byte $EA, $EA, $EA, $EA, $EA, $EA, $EA, $EA, $EA
    ; +38..+45: Side-border opener (CSEL 1->0 at cycle 56, restore at cycle 60+)
    .byte $A9, $C8                        ; +38: LDA #$C8
    .byte $CE, <VIC_CTRL2, >VIC_CTRL2     ; +40: DEC $D016
    .byte $8D, <VIC_CTRL2, >VIC_CTRL2     ; +43: STA $D016
    ; +46..+48: Chain to next block / kernel_done
    .byte $4C, $00, $00

; Sled skip table (32 bytes): sled_off[k] = clamp(22 - k, 0, 18)
; Keeps T0 >= 34 (wrap-free) while placing DEC $D016 across CYC 047..055
sled_off:
    .byte 18, 18, 18, 18, 18, 17, 16, 15
    .byte 14, 13, 12, 11, 10,  9,  8,  7
    .byte  6,  5,  4,  3,  2,  1,  0,  0
    .byte  0,  0,  0,  0,  0,  0,  0,  0

bit_set_tbl:
    .byte $01, $02, $04, $08, $10, $20, $40, $80
bit_clr_tbl:
    .byte $FE, $FD, $FB, $F7, $EF, $DF, $BF, $7F
enable_mask_tbl:
    .byte $00, $01, $03, $07, $0F, $1F, $3F, $7F, $FF
quad_lo:
    .byte $00, $40, $80, $C0

spr_col:
    .byte $0A, $07, $03, $0D, $0E, $04, $08, $05
    .byte $0C, $0F, $09, $02, $07, $03, $0A, $0D

spr_ptr_tbl:
    .byte $80, $81, $82, $83, $80, $81, $82, $83
    .byte $80, $81, $82, $83, $80, $81, $82, $83

init_xp:
    .byte $00, $10, $20, $30, $40, $50, $60, $70
    .byte $80, $90, $A0, $B0, $C0, $D0, $E0, $F0
spr_x_spd:
    .byte $01, $FF, $02, $FE, $01, $FF, $02, $FE
    .byte $03, $FD, $01, $FF, $02, $FE, $03, $FD

init_yp:
    .byte $84, $8A, $0C, $14, $74, $7A, $EC, $F4
    .byte $8E, $18, $7E, $F8, $C0, $92, $40, $06
spr_y_spd:
    .byte $01, $01, $02, $02, $FF, $FF, $FE, $FE
    .byte $01, $02, $FF, $FE, $01, $02, $FF, $FE

sin_x_lo:
    .byte $b2, $b6, $bb, $bf, $c3, $c7, $cc, $d0, $d4, $d8, $dc, $e0, $e5, $e9, $ed, $f1
    .byte $f5, $f9, $fc, $00, $04, $08, $0b, $0f, $13, $16, $1a, $1d, $20, $24, $27, $2a
    .byte $2d, $30, $33, $36, $39, $3b, $3e, $40, $43, $45, $47, $49, $4b, $4d, $4f, $51
    .byte $53, $54, $56, $57, $59, $5a, $5b, $5c, $5d, $5d, $5e, $5f, $5f, $60, $60, $60
    .byte $60, $60, $60, $60, $5f, $5f, $5e, $5d, $5d, $5c, $5b, $5a, $59, $57, $56, $54
    .byte $53, $51, $4f, $4d, $4b, $49, $47, $45, $43, $40, $3e, $3b, $39, $36, $33, $30
    .byte $2d, $2a, $27, $24, $20, $1d, $1a, $16, $13, $0f, $0b, $08, $04, $00, $fc, $f9
    .byte $f5, $f1, $ed, $e9, $e5, $e0, $dc, $d8, $d4, $d0, $cc, $c7, $c3, $bf, $bb, $b6
    .byte $b2, $ae, $a9, $a5, $a1, $9d, $98, $94, $90, $8c, $88, $84, $7f, $7b, $77, $73
    .byte $6f, $6b, $68, $64, $60, $5c, $59, $55, $51, $4e, $4a, $47, $44, $40, $3d, $3a
    .byte $37, $34, $31, $2e, $2b, $29, $26, $24, $21, $1f, $1d, $1b, $19, $17, $15, $13
    .byte $11, $10, $0e, $0d, $0b, $0a, $09, $08, $07, $07, $06, $05, $05, $04, $04, $04
    .byte $04, $04, $04, $04, $05, $05, $06, $07, $07, $08, $09, $0a, $0b, $0d, $0e, $10
    .byte $11, $13, $15, $17, $19, $1b, $1d, $1f, $21, $24, $26, $29, $2b, $2e, $31, $34
    .byte $37, $3a, $3d, $40, $44, $47, $4a, $4e, $51, $55, $59, $5c, $60, $64, $68, $6b
    .byte $6f, $73, $77, $7b, $7f, $84, $88, $8c, $90, $94, $98, $9d, $a1, $a5, $a9, $ae

sin_x_hi:
    .byte $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00
    .byte $00, $00, $00, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01
    .byte $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01
    .byte $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01
    .byte $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01
    .byte $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01
    .byte $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $01, $00, $00
    .byte $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00
    .byte $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00
    .byte $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00
    .byte $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00
    .byte $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00
    .byte $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00
    .byte $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00
    .byte $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00
    .byte $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00, $00

sin_y170:
    .byte $55, $57, $59, $5b, $5d, $5f, $61, $64, $66, $68, $6a, $6c, $6e, $70, $72, $74
    .byte $76, $77, $79, $7b, $7d, $7f, $81, $82, $84, $86, $88, $89, $8b, $8d, $8e, $90
    .byte $91, $93, $94, $95, $97, $98, $99, $9a, $9c, $9d, $9e, $9f, $a0, $a1, $a2, $a3
    .byte $a4, $a4, $a5, $a6, $a6, $a7, $a7, $a8, $a8, $a9, $a9, $a9, $aa, $aa, $aa, $aa
    .byte $aa, $aa, $aa, $aa, $aa, $a9, $a9, $a9, $a8, $a8, $a7, $a7, $a6, $a6, $a5, $a4
    .byte $a4, $a3, $a2, $a1, $a0, $9f, $9e, $9d, $9c, $9a, $99, $98, $97, $95, $94, $93
    .byte $91, $90, $8e, $8d, $8b, $89, $88, $86, $84, $82, $81, $7f, $7d, $7b, $79, $77
    .byte $76, $74, $72, $70, $6e, $6c, $6a, $68, $66, $64, $61, $5f, $5d, $5b, $59, $57
    .byte $55, $53, $51, $4f, $4d, $4b, $49, $46, $44, $42, $40, $3e, $3c, $3a, $38, $36
    .byte $34, $33, $31, $2f, $2d, $2b, $29, $28, $26, $24, $22, $21, $1f, $1d, $1c, $1a
    .byte $19, $17, $16, $15, $13, $12, $11, $10, $0e, $0d, $0c, $0b, $0a, $09, $08, $07
    .byte $06, $06, $05, $04, $04, $03, $03, $02, $02, $01, $01, $01, $00, $00, $00, $00
    .byte $00, $00, $00, $00, $00, $01, $01, $01, $02, $02, $03, $03, $04, $04, $05, $06
    .byte $06, $07, $08, $09, $0a, $0b, $0c, $0d, $0e, $10, $11, $12, $13, $15, $16, $17
    .byte $19, $1a, $1c, $1d, $1f, $21, $22, $24, $26, $28, $29, $2b, $2d, $2f, $31, $33
    .byte $34, $36, $38, $3a, $3c, $3e, $40, $42, $44, $46, $49, $4b, $4d, $4f, $51, $53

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

; Dirty block list (max 8 multiplexed sprites) in BSS below $2000
.segment "BSS"
dirty_spr_lo:   .res 10
dirty_spr_hi:   .res 10

end_of_prog:
.assert end_of_prog <= SPRITE_DEST, error, "Program exceeds $2000 sprite RAM"
