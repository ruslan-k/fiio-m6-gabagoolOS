/* A hand-assembled NES cartridge for the tests (no game, nobody's copyright): blue and red
 * columns scrolling a pixel a frame, 440 Hz on pulse 1, 0x42 at $6000 and the pad at $6001 in the
 * NES's bit order (Right+A read 0x81). iNES mapper 0, 16 KB program at $C000, 8 KB tiles, battery. */
#include <stdint.h>
#include <string.h>
#define NEST_PRG  16384
#define NEST_CHR  8192
#define NEST_SIZE (16 + NEST_PRG + NEST_CHR)
#define NEST_NMI   0xC092
#define NEST_RESET 0xC000
#define NEST_IRQ   0xC0C6
static const uint8_t nest_code[] = {   /* at $C000 */
    0x78,                                    /* C000 reset: sei */
    0xD8,                                    /* C001 cld */
    0xA2, 0xFF,                              /* C002 ldx #$FF */
    0x9A,                                    /* C004 txs */
    0xA9, 0x00,                              /* C005 lda #$00 */
    0x8D, 0x00, 0x20,                        /* C007 sta $2000 */
    0x8D, 0x01, 0x20,                        /* C00A sta $2001 */
    0x85, 0x00,                              /* C00D sta $00 */
    0x85, 0x01,                              /* C00F sta $01 */
    0x2C, 0x02, 0x20,                        /* C011 vb1: bit $2002 */
    0x10, 0xFB,                              /* C014 bpl vb1 */
    0x2C, 0x02, 0x20,                        /* C016 vb2: bit $2002 */
    0x10, 0xFB,                              /* C019 bpl vb2 */
    0xA9, 0x3F,                              /* C01B lda #$3F */
    0x8D, 0x06, 0x20,                        /* C01D sta $2006 */
    0xA9, 0x00,                              /* C020 lda #$00 */
    0x8D, 0x06, 0x20,                        /* C022 sta $2006 */
    0xA2, 0x00,                              /* C025 ldx #$00 */
    0xBD, 0xC7, 0xC0,                        /* C027 pal: lda paldata,x */
    0x8D, 0x07, 0x20,                        /* C02A sta $2007 */
    0xE8,                                    /* C02D inx */
    0xE0, 0x04,                              /* C02E cpx #$04 */
    0xD0, 0xF5,                              /* C030 bne pal */
    0xA9, 0x20,                              /* C032 lda #$20 */
    0x8D, 0x06, 0x20,                        /* C034 sta $2006 */
    0xA9, 0x00,                              /* C037 lda #$00 */
    0x8D, 0x06, 0x20,                        /* C039 sta $2006 */
    0xA2, 0xF0,                              /* C03C ldx #$F0 */
    0xA9, 0x01,                              /* C03E nt: lda #$01 */
    0x8D, 0x07, 0x20,                        /* C040 sta $2007 */
    0xA9, 0x02,                              /* C043 lda #$02 */
    0x8D, 0x07, 0x20,                        /* C045 sta $2007 */
    0xA9, 0x01,                              /* C048 lda #$01 */
    0x8D, 0x07, 0x20,                        /* C04A sta $2007 */
    0xA9, 0x02,                              /* C04D lda #$02 */
    0x8D, 0x07, 0x20,                        /* C04F sta $2007 */
    0xCA,                                    /* C052 dex */
    0xD0, 0xE9,                              /* C053 bne nt */
    0xA9, 0x00,                              /* C055 lda #$00 */
    0xA2, 0x40,                              /* C057 ldx #$40 */
    0x8D, 0x07, 0x20,                        /* C059 at: sta $2007 */
    0xCA,                                    /* C05C dex */
    0xD0, 0xFA,                              /* C05D bne at */
    0xA9, 0x01,                              /* C05F lda #$01 */
    0x8D, 0x15, 0x40,                        /* C061 sta $4015 */
    0xA9, 0xBF,                              /* C064 lda #$BF */
    0x8D, 0x00, 0x40,                        /* C066 sta $4000 */
    0xA9, 0x00,                              /* C069 lda #$00 */
    0x8D, 0x01, 0x40,                        /* C06B sta $4001 */
    0xA9, 0xFD,                              /* C06E lda #$FD */
    0x8D, 0x02, 0x40,                        /* C070 sta $4002 */
    0xA9, 0x00,                              /* C073 lda #$00 */
    0x8D, 0x03, 0x40,                        /* C075 sta $4003 */
    0xA9, 0x42,                              /* C078 lda #$42 */
    0x8D, 0x00, 0x60,                        /* C07A sta $6000 */
    0xA9, 0x00,                              /* C07D lda #$00 */
    0x8D, 0x05, 0x20,                        /* C07F sta $2005 */
    0x8D, 0x05, 0x20,                        /* C082 sta $2005 */
    0xA9, 0x80,                              /* C085 lda #$80 */
    0x8D, 0x00, 0x20,                        /* C087 sta $2000 */
    0xA9, 0x0A,                              /* C08A lda #$0A */
    0x8D, 0x01, 0x20,                        /* C08C sta $2001 */
    0x4C, 0x8F, 0xC0,                        /* C08F loop: jmp loop */
    0x48,                                    /* C092 nmi: pha */
    0x8A,                                    /* C093 txa */
    0x48,                                    /* C094 pha */
    0x2C, 0x02, 0x20,                        /* C095 bit $2002 */
    0xA9, 0x01,                              /* C098 lda #$01 */
    0x8D, 0x16, 0x40,                        /* C09A sta $4016 */
    0xA9, 0x00,                              /* C09D lda #$00 */
    0x8D, 0x16, 0x40,                        /* C09F sta $4016 */
    0xA2, 0x08,                              /* C0A2 ldx #$08 */
    0xAD, 0x16, 0x40,                        /* C0A4 rd: lda $4016 */
    0x4A,                                    /* C0A7 lsr a */
    0x66, 0x01,                              /* C0A8 ror $01 */
    0xCA,                                    /* C0AA dex */
    0xD0, 0xF7,                              /* C0AB bne rd */
    0xA5, 0x01,                              /* C0AD lda $01 */
    0x8D, 0x01, 0x60,                        /* C0AF sta $6001 */
    0xE6, 0x00,                              /* C0B2 inc $00 */
    0xA5, 0x00,                              /* C0B4 lda $00 */
    0x8D, 0x05, 0x20,                        /* C0B6 sta $2005 */
    0xA9, 0x00,                              /* C0B9 lda #$00 */
    0x8D, 0x05, 0x20,                        /* C0BB sta $2005 */
    0xA9, 0x80,                              /* C0BE lda #$80 */
    0x8D, 0x00, 0x20,                        /* C0C0 sta $2000 */
    0x68,                                    /* C0C3 pla */
    0xAA,                                    /* C0C4 tax */
    0x68,                                    /* C0C5 pla */
    0x40,                                    /* C0C6 irq: rti */
    0x0F, 0x16, 0x2A, 0x12,                  /* C0C7 paldata: .byte $0F, $16, $2A, $12 */
};
static void nest_make(uint8_t *rom /* NEST_SIZE */)
{
    memset(rom, 0, NEST_SIZE);
    memcpy(rom, "NES\x1a", 4);
    rom[4] = 1;                                            /* 16 KB of program */
    rom[5] = 1;                                            /* 8 KB of tiles */
    rom[6] = 0x02;                                         /* mapper 0, battery, horizontal mirroring */
    uint8_t *prg = rom + 16, *chr = rom + 16 + NEST_PRG;
    memcpy(prg, nest_code, sizeof nest_code);
    static const uint16_t vec[3] = { NEST_NMI, NEST_RESET, NEST_IRQ };
    for (int i = 0; i < 3; i++) { prg[0x3FFA + 2 * i] = vec[i] & 0xff; prg[0x3FFB + 2 * i] = vec[i] >> 8; }
    for (int i = 0; i < 8; i++)
    {
        chr[16 + i] = chr[24 + i] = 0xFF;                  /* tile 1: colour 3, blue, all over */
        chr[32 + i] = i & 1 ? 0x55 : 0xAA;                 /* tile 2: colour 1, red, in checks */
    }
}
