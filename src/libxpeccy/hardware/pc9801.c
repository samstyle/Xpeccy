// NEC PC98xx
// CPU: 8086/v30/286/386/486
// Hardware: almost IBM PC

// BIOS map for emulator:
// 32KB @ +0 is ITF, bootloader - from start
// 96KB @ +32KB is IPL, bios + basic n88
// sound.rom in SND
// font.rom in Font

#include "../video/upd7220.h"

#define regSND14 reg[47]
#define regSND15 reg[48]
#define regCol	reg[49]		// current color (16col mode)

#define regKBDm reg[50]		// mode
#define regKBDc reg[51]		// command
#define regKBDs	reg[52]		// status (oe,fe,pe)
#define regKBDd	reg[53]		// last transfered byte

#define fntSL	reg[55]		// kanjirom data position
#define fntSH	reg[56]
#define fntLN	reg[57]

#define regHDDCtrl reg[60]

#define regMDD	reg[61]		// 7fdd value (mouse)
#define regMHz	reg[62]		// mouse int freq in Hz (15,30,60,120)
#define regMDX	reg[63]
#define regMDY	reg[64]

// system ports
#define portB	reg[65]
#define portC	reg[66]
#define regBE	reg[67]		// port be
// dipswitches
#define DIPSW1	reg[71]
#define DIPSW2	reg[72]
#define DIPSW3	reg[73]
// memswitches
#define MEMSW(_n) reg[73+(_n)]	// 73-78, 6 switches
// registers
#define reg7C	reg[80]
#define reg7En	reg[81]		// 0,1,2,3 - current number for 7E writing
#define reg7E(_n) reg[82 + ((_n) & 3)]	// 82,83,84,85
#define regA6	reg[86]

#define flgNMI	flag[0]
#define flgVSync flag[1]	// VSync flip-flop: set @ vsync, reset on port 64 write. 0 means vsync interrupt allowed
//#define flg16col flag[2]	// video: 16 colors mode
#define flgA20	flag[3]		// A20 mask on
#define flgRomIPL flag[4]	// 1:IPL(bios) on E8000..FFFFF, 0:ITF(bootloader)
#define flgMIE	flag[5]		// mouse timer int enabled
#define flgHDR	flag[6]		// ready to read hdd data through dma
#define flgHDW	flag[7]		// ready to write hdd data through dma

#include "../spectrum.h"

// ram
int pc98xx_ram_rd(int adr, void* p) {
	Computer* comp = (Computer*)p;
	return (adr < comp->mem->ramSize) ? comp->mem->ramData[adr] : 0xff;
}

void pc98xx_ram_wr(int adr, int val, void* p) {
	Computer* comp = (Computer*)p;
	if (adr < comp->mem->ramSize)
		comp->mem->ramData[adr] = val & 0xff;
}

int get_kcg_ram_adr(int jh, int jl, int ln, int r) {
	int adr = jl & 0x7f;				// 21-7e for page 76, a1-fe for page 77, max space is 8K with holes
	if (jh == 0x57) adr += 0x80;
	adr <<= 5;
	adr += (ln & 0x0f);				// add line
	if (r) adr += 0x10;	// right side
	return adr;
}

// video
// TODO:a4000..a4fff - CG window (kanji rom access)
// a5000..a7fff is empty?
int pc98xx_vid_rd(int adr, void* p) {
	Computer* comp = (Computer*)p;
	adr %= (MEM_128K + MEM_32K);	// 20000-27fff text, 0..1ffff - gfx
	int r;
	if (adr < 0x4000) {			// text vram (vid->oam)
		r = comp->vid->oam[adr] & 0xff;
		switch (adr) {
			case 0x03fe2:			// 48 <- ITF init values, if write is enabled by DIPSW2-4
			case 0x03fe6:			// 05
			case 0x03ff6:			// 00
			case 0x03ffa:			// 00
				printf("%X : rd SWx: %X = %.2X\n", comp->cpu->cs.base + comp->cpu->oldpc, adr, r);
				break;
			case 0x03ff2:			// 01
				r = 0x00;	// high 4 bits: boot device (0000:default - hd fdc, hdd, basic)
				printf("%X : rd MSW5 = %.2X\n", comp->cpu->cs.base + comp->cpu->oldpc, r);
				break;
			case 0x03fea:			// 03/04 (512K/640K)
				r = 0x0c;	// b6:initial screen black, b3:x86, b0..2:640Kb
				break;
			case 0x03fee:			// 00/08 (sound rom present/absent)
				r = 0x00;
				if (comp->ts->rom.data != NULL) r |= 8;		// sound rom
				break;
		}
	} else if (adr < 0x5000) {
		if ((comp->fntSH == 0x56) || (comp->fntSH == 0x57)) {
			if (comp->fntSL > 0x1f) {
				adr = get_kcg_ram_adr(comp->fntSH, comp->fntSL, adr & 15, !(comp->fntLN & 0x20));
				r = comp->vid->oam[MEM_16K + adr];
			} else {
				r = 0xff;
			}
		} else {
			adr = (((comp->fntSH * 0x60) + comp->fntSL + 0x40) << 5) | ((adr >> 1) & 0x0f) | ((adr & 1) << 4);	// adr b0=r/l, b1..4=row
			r = vid_fnt_rd(comp->vid, adr);
		}
	} else if (adr < 0x8000) {
		r = 0xff;
	} else if (comp->reg7C & 0x80) {	// cg mode
		if (comp->reg7C & 0x40) {	// rmw - ignore reading
			r = 0xff;
		} else {
			adr &= 0x7fff;				// lock in plane
			if (comp->regA6 & 1) adr |= MEM_128K;	// 2nd screen
			r = 0;
			if (!(comp->reg7C & 1) && (comp->vid->ram[adr + 0x8000] == comp->reg7E(0))) r |= 1;
			if (!(comp->reg7C & 2) && (comp->vid->ram[adr + 0x10000] == comp->reg7E(1))) r |= 2;
			if (!(comp->reg7C & 4) && (comp->vid->ram[adr + 0x18000] == comp->reg7E(2))) r |= 4;
			if (!(comp->reg7C & 8) && (comp->vid->ram[adr] == comp->reg7E(3))) r |= 8;
		}
	} else {				// normal mode gfx mem read
		adr &= (MEM_128K - 1);			// intens.plane is at vadr 0; color planes at 8000,10000,18000
		if (comp->regA6 & 1) adr |= MEM_128K;	// select 2nd screen
		r = comp->vid->ram[adr] & 0xff;
	}
	return r;
}

void pc98xx_vid_wr(int adr, int val, void* p) {
	Computer* comp = (Computer*)p;
	adr %= (MEM_128K + MEM_32K);	// 32K of text vmem + 4x32K of gfx mem
	unsigned char v;
	if (adr < 0x4000) {			// text vmem
		comp->vid->oam[adr] = val;
		switch(adr) {
			case 0x03fe2:
			case 0x03fe6:
			case 0x03fea:
			case 0x03fee:
			case 0x03ff2:
			case 0x03ff6:
				printf("wr SWx: %X,%.2X\n", adr, val);
				break;
		}
	} else if (adr < 0x5000) {
		// symbols in pages 56,57 (5620-567f, 5720-577f) stored in kcg-ram
		if ((comp->fntSH == 0x56) || (comp->fntSH == 0x57)) {
			if (comp->fntSL > 0x1f) {
				adr = get_kcg_ram_adr(comp->fntSH, comp->fntSL, adr & 15, !(comp->fntLN & 0x20));
				comp->vid->oam[MEM_16K + adr] = val;
			}
		}
	} else if (adr < 0x8000) {
		// nothing
	} else if (comp->reg7C & 0x80) {	// special mode
		adr &= 0x7fff;					// lock in plane
		if (comp->regA6 & 1) adr |= MEM_128K;
		if (comp->reg7C & 0x40) {			// rmw
			if (!(comp->reg7C & 1)) {v = comp->vid->ram[adr + 0x8000]; v &= ~val; v |= (comp->reg7E(0) & val); comp->vid->ram[adr + 0x8000] = v;}
			if (!(comp->reg7C & 2)) {v = comp->vid->ram[adr + 0x10000]; v &= ~val; v |= (comp->reg7E(1) & val); comp->vid->ram[adr + 0x10000] = v;}
			if (!(comp->reg7C & 4)) {v = comp->vid->ram[adr + 0x18000]; v &= ~val; v |= (comp->reg7E(2) & val); comp->vid->ram[adr + 0x18000] = v;}
			if (!(comp->reg7C & 8)) {v = comp->vid->ram[adr]; v &= ~val; v |= (comp->reg7E(3) & val); comp->vid->ram[adr] = v;}
		} else {					// tdw
			if (!(comp->reg7C & 1)) comp->vid->ram[adr + 0x8000] = comp->reg7E(0);
			if (!(comp->reg7C & 2)) comp->vid->ram[adr + 0x10000] = comp->reg7E(1);
			if (!(comp->reg7C & 4)) comp->vid->ram[adr + 0x18000] = comp->reg7E(2);
			if (!(comp->reg7C & 8)) comp->vid->ram[adr] = comp->reg7E(3);
		}
	} else {
		adr &= (MEM_128K - 1);
		if (comp->regA6 & 1) adr |= MEM_128K;
		comp->vid->ram[adr] = val;
	}
}

int pc98xx_vex_rd(int adr, void* p) {			// intence plane (E0000 -> vram 0)
	return pc98xx_vid_rd(MEM_128K + (adr & 0x7fff), p);
}

void pc98xx_vex_wr(int adr, int val, void* p) {
	pc98xx_vid_wr(MEM_128K + (adr & 0x7fff), val, p);
}

// bios
int pc98xx_bios_rd(int adr, void* p) {
	Computer* comp = (Computer*)p;
	adr = mem_get_phys_adr(comp->mem, adr);		// full rom address
//	adr -= 0xe8000;
	return comp->mem->romData[adr & comp->mem->romMask];
}

// sound board bios (cc000-cffff)
int pc98xx_snd_mrd(int adr, void* p) {
	Computer* comp = p;
	return tsReadRom(comp->ts, adr & 0x3fff);
}

// external bioses
int pc98xx_fdc_mrd(Computer* comp, int adr) {
	adr &= 0xfff;
	if ((comp->dif->rom == NULL) || (adr >= comp->dif->romsz)) return 0xff;
	return comp->dif->rom[adr];
}

int pc98xx_hdc_mrd(Computer* comp, int adr) {
	adr &= 0xfff;
	if ((comp->ide->rom == NULL) || (adr >= comp->ide->romsz)) return 0xff;
	return comp->ide->rom[adr];
}

int pc98xx_rex_mrd(int adr, void* p) {
	Computer* comp = p;
	int res = -1;
	switch((adr >> 12) & 15) {
		case 0: res = pc98xx_fdc_mrd(comp, adr); break;		// d0000 (2hdif.rom, 4K)
		case 7: res = pc98xx_hdc_mrd(comp, adr); break;		// d7000 (sasi.rom, 4K)
	}
	return res;
}

// adr bus width 20 bit
// max.adr = FFFFF (1MB)
// page size = 4096 bytes

// TODO:
// d4000-d5fff	gp/ib interface rom
// d0000-d3fff	rs232 rom
// cc000-cffff	sound board rom

// TODO:memory switches (see 'pc98 programmers bible')

// A3FE2/E3FE2:default 0x48
// b6,7	: stop bits (01:1, 10:1.5, 11:2)
// b5	: parity value
// b4	: parity check on
// b2,3	: data bits (10:7, 11:8)
// b1	: transmission method (0:full duplex, 1:half duplex)
// b0	: X parameter on (?)

// A3FE6/E3FE6:default 05
// b7	: S parameter on (?)
// b6	: return key (0:cr, 1:cr+lf)
// b5	: CR code (cr/cr+lf)
// b0..4: bodrate (0000: none, others: 75*2^(n-1): 75,150,300,600... 9600)

// A3FEA/E3FEA:default 04
// b7	: DEL code (0:term-08,io-7F, 1:00/00)
// b6	: initial text mode screen color (0:white, 1:black)
// b5	: cpu clock? (10 / 8 or 16 MHz)
// b4	: cpu is v30
// b3	: cpu is x86
// b0..2: memory size (128/256/384/512/640/768 KB)

// A3FEE/E3FEE:default 00
// b7	: expansion rom on CE000-CFFFF (X:user unavailable)
// b6	: expansion rom on CA000-CBFFF (X:user unavailable)
// b5	: GP/IB rom @ D4000-D5FFF (0:off, 1:on)
// b4	: RS232/BRANCH4670 rom @ D0000-D3FFF
// b3	: sound rom @ CC000-CFFFF
// b2	: expansion rom @ C8000-C9FFF
// b0,1	: 00

// A3FF2/E3FF2:default 01
// b4..7: boot device (0000:default, 0010:dd fdc, 0100:hd fdc)
// b3	: screen hard copy (0:b/w, 1:color)
// b2	:
// b1	:
// b0	: printer present

// A3FF6:default 00
// b6,7	: unused
// b5	: phone control
// b4	: extend function control
// b3	: memory mode
// b0..2: unused

// TODO: highres mode memory map is different
// Memory map (normal mode):
// 00000-9ffff - ram (max 640KB)
// a0000-a7fff - text video mode data (+memswitches)
// a5000-a7fff - unused
// a8000-bffff - graphics video mode data (layers 0-2)
// c0000-dffff - expansion roms
// e0000-e7fff - video ram (optional - layer 3)
// e8000-fffff - bios
// reset @ ffff:0000 = ffff0

// Memory map (highres mode):
// 00000-7ffff - ram (512KB)
// 80000-bffff - ram window (256KB)
// c0000-dffff - graphic vram (128KB x 4)
// e0000-e4fff - text vram (+memswitches)
// e5000-e7fff - expansion roms (?)
// e8000-fffff - bios

// NOTE: minimum page size is 64K for 24bit address bus / 4K for 20bit
void pc98xx_mem_map(Computer* comp) {
	memSetBank(comp->mem, 0x00, MEM_RAM, 0, MEM_1M, pc98xx_ram_rd, pc98xx_ram_wr, comp);	// ram (1M, 640K enabled)
	memSetBank(comp->mem, 0xa0, MEM_EXT, 0, MEM_128K, pc98xx_vid_rd, pc98xx_vid_wr, comp);	// video ram (128K)

	memSetBank(comp->mem, 0xc0, MEM_EXT, 0, MEM_128K, NULL, NULL, comp);			// expand roms (128K), reserved
	memSetBank(comp->mem, 0xcc, MEM_ROM, 1, MEM_16K, pc98xx_snd_mrd, NULL, comp);		// sound.rom (16K)
	memSetBank(comp->mem, 0xd0, MEM_ROM, 2, MEM_64K, pc98xx_rex_mrd, NULL, comp);		// d0000-dffff : 2hdif.rom (4K), sasi.rom(4K)

	memSetBank(comp->mem, 0xe0, MEM_EXT, 0, MEM_32K, pc98xx_vex_rd, pc98xx_vex_wr, comp);	// video ram (32K)
	if (comp->flgRomIPL) {
		memSetBank(comp->mem, 0xe8, MEM_ROM, 1, MEM_32K, pc98xx_bios_rd, NULL, comp);		// bios (96K)
		memSetBank(comp->mem, 0xf0, MEM_ROM, 2, MEM_32K, pc98xx_bios_rd, NULL, comp);
		memSetBank(comp->mem, 0xf8, MEM_ROM, 3, MEM_32K, pc98xx_bios_rd, NULL, comp);
	} else {
		memSetBank(comp->mem, 0xe8, MEM_ROM, 0, MEM_32K, pc98xx_bios_rd, NULL, comp);		// itf (32K) in every page (check this)
		memSetBank(comp->mem, 0xf0, MEM_ROM, 0, MEM_32K, pc98xx_bios_rd, NULL, comp);
		memSetBank(comp->mem, 0xf8, MEM_ROM, 0, MEM_32K, pc98xx_bios_rd, NULL, comp);
	}
}

void pc98xx_reset(Computer* comp) {
	comp->DIPSW1 = 0x80;	// b0=0:15MHz dots, 50Hz frame in current layout
	comp->DIPSW2 = 0x23;	// b2:40cpl; b4:init memsw; b5:disable hdd
	comp->DIPSW3 = 0x22;	// b0:fdc mode is fixed (0:controlled by BE); (if b0=1) b1:1mb fdc mode, 0 if 640kb
	if (comp->cpu->core->type == CPU_V30) comp->DIPSW3 |= 0x80;	// b7=1
	comp->portB = 0x00;	// b3:1=highres
	comp->portC = 0xff;
	comp->flgVSync = 1;	// disabled
	comp->flgA20 = 1;	// unmask A20
	comp->flgRomIPL = 1;
	comp->flgMIE = 0;
	comp->mouse->ns = 0;
	comp->regKBDs = 0;
	comp->regBE = 0;
	pc98xx_mem_map(comp);
	comp->keyb->lock = 0;
	kbd_set_type(comp->keyb, KBD_NEC98XX);
	upd7220_reset(comp->vid, comp->vid->u7220a);
	upd7220_reset(comp->vid, comp->vid->u7220b);
	vid_set_mode(comp->vid, VID_PC98XX);
	vid_set_resolution(comp->vid, 640, 400);
	comp->vid->linedbl = 0;
	if (comp->DIPSW1 & 1) {
		vid_upd_timings(comp->vid, 1000/24);
	} else {
		vid_upd_timings(comp->vid, 1000/15);
	}
	fdc_set_hd(comp->dif->fdc, 1);
	dma_reset(comp->dma1);
	pit_reset(comp->pit);
	pic_reset(comp->mpic);
	pic_reset(comp->spic);
	uart_reset(comp->uart);
	tsReset(comp->ts);
	comp->ts->r_stat = 0;
	difReset(comp->dif);
	if (!(comp->DIPSW3 & 1)) {
		fdc_set_hd(comp->dif->fdc, !!(comp->DIPSW3 & 2));	// 0:DD, 1:HD
	}
}

// DIPSW1
// b0	display clk - 1:24KHz, 0:15KHz (system port)
// b1	superimpose mode
// b2	digital display (printer port)
// b3	if on, switch floppies 1-2/3-4 (default: 1-2 internal, 3-4 external)
// b4,5	rs232 transfer mode (mouse port)
// b6	-
// b7	1:16col, 0:8col mode (printer port)

// DIPSW2 (23)
// b0	0:LT mode, 1:normal
// b1	0:terminal mode, 1:basic mode
// b2	0:80, 1:40 chars/line
// b3	0:20, 1:25 char lines/screen
// b4	0:fix memory switches, 1:init memory switches
// b5	0:disable internal hdd
// b6	-
// b7	gdc dot clk: 0:5mhz, 1:2.5MHz	(640/320 dots/line)

// DIPSW3
// b0	0:fdd type may be switched (port BE), 1:fixed mode (see b1)
// b1	0:fdd is dd, 1:fdd is hd
// b2	-
// b3	-
// b4	-
// b5	0:512K, 1:640K (mouse port)
// b6	-
// b7	cpu 0:x86, 1:v30 (mouse port)

// uPD8255 - misc data (rs232,soft reset,misc flags) (31,33,35,37)
// portA (31)	system switch, DIPSW2 full (ro) - see above
// portB (33r)	b0:CDAT (upd4990 data out)
//		b1:EMCK (ext.ram parity error)
//		b2:IMCK (int.ram parity error)
//		b3:CRTT (1:24KHz, 0:15KHz) - display hires, DIPSW1-0
//		b4:INT3 (HDD)
//		b5:CD - RS232
//		b6:CS - RS232
//		b7:CI - RS232
// portC (35r)	b0:RXRE - RS232
//		b1:TXEE - RS232
//		b2:TXRE - RS232
//		b3:BUZ (1:speaker off, 0:on)
//		b4:MCKEN enable memory check, portB EMCK/IMCK
//		b5:SHUT1 (0x:continue execution after reset; 10:soft.reset 11:hard.reset)
//		b6:PSTBM (printer)
//		b7:SHUT0
// portC (35w)	see portC rd
// portC (37w)	b0:DT
//		b1,2,3:ADR0,1,2
//		meaning: write bit(ADR)=DT

int pc98xx_ppia_rd(void* comp) {return ((Computer*)comp)->DIPSW2;}
int pc98xx_ppib_rd(void* ptr) {
	Computer* comp = (Computer*)ptr;
	int res = comp->portB & 0xf6;
	if (comp->DIPSW1 & 1) res |= 8;
	if (comp->rtc->data) res |= 1;
	return res;
}
int pc98xx_ppic_rd(void* p) {
	Computer* comp = p;
	return comp->portC;
}
void pc98xx_ppia_wr(int val, void* p) {}
void pc98xx_ppib_wr(int val, void* p) {}
void pc98xx_ppich_wr(int val, void* p) {
	Computer* comp = p;
	comp->portC &= 0x0f;
	comp->portC |= (val & 0xf0);
}
void pc98xx_ppicl_wr(int val, void* p) {
	Computer* comp = p;
	comp->portC &= 0xf0;
	comp->portC |= (val & 0x0f);
}

int pc98xx_sys_rd(Computer* comp, int adr) {
	return ppi_rd(comp->ppi, (adr >> 1) & 3);
}

void pc98xx_sys_wr(Computer* comp, int adr, int val) {
	ppi_wr(comp->ppi, (adr >> 1) & 3, val);
}

// uPD8253 - PIT (rw:71,73,75, w:77), timer
// adr 1..3 -> pit adr 0..2
int pc98xx_pit_rd(Computer* comp, int adr) {
	return pit_rd(comp->pit, (adr >> 1) & 7);
}

void pc98xx_pit_wr(Computer* comp, int adr, int val) {
	pit_wr(comp->pit, (adr >> 1) & 7, val);
}

// uPD8259 - PIC
// a3:0-master,1-slave
// a1:PIC A0
// pic	master	0:timer
//		1:keyboard
//		2:crtv (vsync)
//		3,5,6: external bus int
//		4:rs232
//		7:slave
//	slave	0:printer (v30 only)
//		1:hdd
//		2:dd fdc
//		3:hd fdc
//		4:fm sound
//		5:mouse
//		6:coprocessor (v30 only)
int pc98xx_pic_rd(Computer* comp, int adr) {
	return pic_rd((adr & 8) ? comp->spic : comp->mpic, (adr >> 1) & 1);
}

void pc98xx_pic_wr(Computer* comp, int adr, int val) {
	pic_wr((adr & 8) ? comp->spic : comp->mpic, (adr >> 1) & 1, val);
}

// uPD4990 - clock/calendar RTC (serial data transfer) (20,33)
void pc98xx_rtc_wr(Computer* comp, int adr, int val) {
	upd4990_wr(comp->rtc, val);
}

// uPD8237 - DMA controller
// ch0: HDD
// ch1: not used
// ch2: uPD765, 1MB fdd
// ch3: uPD765, 640K fdd

static const int dma_ctrl_regs[8] = {DMA_CR, DMA_RR, DMA_CMR, DMA_MR, DMA_BTR, DMA_RES, DMA_MRES, DMA_WAMR};

// 11:cmd, 13:request, 15:single mask, 17:mode, 19:clear byte pointer flip/flop, 1b:mask clear, 1d:clear mask?, 1f:all mask
int pc98xx_dma_rd(Computer* comp, int adr) {
	int res = -1;
	int ch = (adr >> 2) & 3;
	if (adr & 0x20) {
		// bank
		switch ((adr >> 1) & 3) {
			case 0: res = dma_rd(comp->dma1, DMA_CH_PAR, 1); break;
			case 1: res = dma_rd(comp->dma1, DMA_CH_PAR, 2); break;
			case 2: res = dma_rd(comp->dma1, DMA_CH_PAR, 3); break;
			case 3: res = dma_rd(comp->dma1, DMA_CH_PAR, 0); break;
		}
	} else if (adr & 0x10) {
		res = dma_rd(comp->dma1, dma_ctrl_regs[(adr >> 1) & 7], 0);
	} else {
		res = dma_rd(comp->dma1, (adr & 2) ? DMA_CH_CWR : DMA_CH_CAR, ch);
	}
	return res;
}

void pc98xx_dma_wr(Computer* comp, int adr, int val) {
	int ch = (adr >> 2) & 3;
	if (adr & 0x20) {				// 21,23,25,27: bank
		switch ((adr >> 1) & 3) {
			case 0: dma_wr(comp->dma1, DMA_CH_PAR, 1, val); break;
			case 1: dma_wr(comp->dma1, DMA_CH_PAR, 2, val); break;
			case 2: dma_wr(comp->dma1, DMA_CH_PAR, 3, val); break;
			case 3: dma_wr(comp->dma1, DMA_CH_PAR, 0, val); break;
		}
	} else if (adr & 0x10) {	// b1,2,3 = command
		dma_wr(comp->dma1, dma_ctrl_regs[(adr >> 1) & 7], 0, val);
	} else {		// b1 = 0:adr/1:cnt, b2,3 = channel
		dma_wr(comp->dma1, (adr & 2) ? DMA_CH_BWCR : DMA_CH_BAR, ch, val);
	}
}

int pc98xx_mrd(Computer*, int, int);
int pc98_dma_mrd(int adr, int w, void* ptr) {
	Computer* comp = (Computer*)ptr;
	xreg16 r;
	r.l = pc98xx_mrd(comp, adr, 0);
	r.h = w ? pc98xx_mrd(comp, adr+1, 0) : 0;
	return r.w;
}

void pc98xx_mwr(Computer*, int, int);
void pc98_dma_mwr(int adr, int val, int w, void* ptr) {
	Computer* comp = (Computer*)ptr;
	xreg16 r;
	r.w = val;
	pc98xx_mwr(comp, adr, r.l);
	if (w) pc98xx_mwr(comp, adr+1, r.h);
}

// uPD8251 - usart, keyboard controller (rw:41,rw:43)
// 41 - data
// 43 - status/cmd
// status:
// b5 FE:framing error
// b4 OE:overrun error (pressing key w/o reading previous one)
// b3 PE:parity error
// b1 RxRDY: data is ready (=rd drq)
// mode:
// b0,1: bitrate (00:no, 01:x1, 10:x16, 11:x64)
// b2,3: symbol size (00:5bits, 01:6bits, 10:7bits, 11:8bits)
// b4: parity check on
// b5: parity mode (1:odd, 0:even)
// b6,7: stop bit count (00:no, 01:1bit, 10:1.5bits???, 11:2bits)
// cmd:
// b6 IR:internal reset (1:go to initial mode)
// b5 RTS:1:stop keycode generation
// b4 ER:error reset (reset FE,OE,PE in status reg)
// b3 RST:reset
// b2 RXE:reciever enabled usart->comp enabled
// b1 RTY:1:retry last symbol
// b0 TXEN: comp->usart enabled

int uart_kbd_rd(void* p) {
	int res = kbd_rd((Keyboard*)p, 0);
	return res;
}

void uart_kbd_wr(int data, void* p) {
	kbd_wr((Keyboard*)p, 0, data);
}

int pc98xx_kbd_rd(Computer* comp, int adr) {
	return uart_rd(comp->uart, adr >> 1);
}

void pc98xx_kbd_wr(Computer* comp, int adr, int data) {
	uart_wr(comp->uart, adr >> 1, data);
}

// uPD7220 - video(txt)
// text GDC
// == 60, 62 - upd7220 rd/wr
// 60:0	rd	b7:light pen detect
//		b6:hblank
//		b5:vsync
//		b4:dma execution in process
//		b3:drawing in process
//		b2:fifo buffer full
//		b1:fifo buffer empty
//		b0:data ready
// 60:0	wr	gdc parameter write
// 62:1	rd	gdc data read
// 62:1	wr	gdc command write

// 64:2	wr	crt interrupt reset
// 66:3		?
// 68:4 rd	[PC-H98, PC-9821, PC-9801BA2･BS2･BX2･BA3･BX3･BX4･NS/A]
//		b7: KAC mode (0:code access, 1:dot access)
//		b6: NVMW permit (0:write disabled, 1:write enabled)
//		b3: column width (0:80 symbols, 1:40 symbols)
//		b2: graph mode (0:color, 1:mono)
//		b0: atr4 (0:vertical line, 1:simple graf)
// 68:4	wr	mode flip-flop
//		b0:flag
//		b1,2,3:param.nr:
//		000:atr4 (1:graph / 0:vertical line) : b4 of text attribute
//		001:graph mode (1:mono / 0:color)
//		010:column size (1:40 / 0:80 chars)
//		011:ank font select (1:16dots, 0:8dots)
//		100:88 graph mode (1:200 lines / 0:crt lines)
//		101:kanji access (1:dot mode / 0:code mode). dot mode: stop output chars, can read kanji data all time; code mode: display chars, allow kanji data access on VSync only
//		110:static memory (1:enable / 0:disable)	allow writing to text area 3FE2~3FFE (A000: @normal mode, E000: @highres)
//		111:allow display (1:enable / 0:disable)	text & graphic
// 6a:5	wr	mode flip-flop 2
//		b0:flag
//		b1-7:param nr:
//		0000000:color select (1:16col / 0:8col)
//		0000010:enhanced mode (1:enhanced / 0:compatible)
//		others:reserved
// 6c:6	wr	border color: b4,5,6 = b,r,g
// 6e:7		?

int pc98xx_gdc_rd(Computer* comp, int adr) {
	int res = -1;
	adr = (adr >> 1) & 7;
	switch (adr) {
		case 0:
		case 1: res = upd7220_rd(comp->vid, comp->vid->u7220a, adr); break;
		case 2: break;
		case 3: break;
		// 68: read
		case 4: break;
		case 5: break;
		case 6: break;
		case 7: break;
	}
	return res;
}

void pc98xx_gdc_wr(Computer* comp, int adr, int val) {
	adr = (adr >> 1) & 7;
	switch(adr) {
		case 0:
		case 1: upd7220_wr(comp->vid, comp->vid->u7220a, adr, val); break;
		// 64: wr any value will reset vsync int flip-flop, int0A will occur @ next vsync start
		case 2: comp->flgVSync = 0; break;
		// 66: text mode picture brightness (?)
		case 3: break;
		// 68: mode flip-flop 1
		case 4: switch((val >> 1) & 7) {
				case 0: break;						// atr sel
				case 1: comp->vid->greyscale = val & 1; break;		// graphic mode (mono/color)
				case 2: printf("40/80 chars: %i\n", val & 1);
					comp->vid->vga.cpl = (val & 1) ? 40 : 80;
					break;
				case 3: comp->vid->high = (val & 1);			// ank font size (0:8dots, 1:16dots)
					printf("fontsel: %s\n", val & 1 ? "8x16" : "8x8");
					break;
				case 4: break;						// line count (200/crt)
				case 5: comp->vid->latch = val & 1; break;		// kac mode
				case 6: break;						// nvmw permit
				case 7: comp->vid->nogfx = !(val & 1); break;		// enable display
			}
			break;
		// 6a: mode flip-flop 2
		case 5: switch ((val >> 1) & 0x7f) {
				case 0: comp->vid->vbuf = (val & 1) ? 0x0f : 0x07; break;	// color mask. 8/16col
				case 2: break;					// grcg / ecg
				// there are others [undocumented] flags on different pc98xx models
			}
			break;
		// 6c: border color
		case 6: comp->vid->brdcol = (val >> 4) & 7;break;
		// 6e: monitor refresh rate (higher models)
		case 7: break;
	}
}

// upd52611 - crt controller for text mode
// 70:0	wr	Line counter initial value (0)			PL
// 72:1	wr	Character bodyface line number (15)		BL
// 74:2	wr	Character Lines Number (15) - char height	CL
// 76:3	wr	Smooth Scroll Lines Count			SSL
// 78:4	wr	Scroll Area Above Position Lines Number		SUR
// 7a:5	wr	Scroll Area Lines Number			SDR

// 7c:6	wr	Fast Graphics Mode Register:
//		b0..3: p0..3 disable
//		b6:rmw mode if b7=1 (0:tdw/tcr; 1:rmw write, ignore read)
//			tdw write - drop cpu data, take tile register for this plane;
//			tcr read - return b0..3 set if plane data is equal tile register for this plane
//			rmw write - vmem = (vmem & ~data) | (tile & data)	(vmem is video mem data, data is cpu data, tile is tile register for this plane)
//		b7:cg mode (0:off, write data to selected plane; 1:on, see b6 to detect write mode)
//		if cg=1, b0..3 is "plane disabled" bits for p0..3; if plane bit is 0, write operation works for this plane
// 7e:7	wr	Tile Register 0-3

int pc98xx_crt_rd(Computer* comp, int adr) {
	int res = -1;
	adr = (adr >> 1) & 7;
	switch (adr) {
		case 0: break;
		case 1: break;
		case 2: break;
		case 3: break;
		case 4: break;
		case 5: break;
		case 6: break;
		case 7: break;
	}
	return res;
}

void pc98xx_crt_wr(Computer* comp, int adr, int val) {
	adr = (adr >> 1) & 7;
	switch (adr) {
		case 0: comp->vid->regCharBegin = val & 0x1f; break; // 0
		case 1: comp->vid->regCharEnd = val & 0x1f; break; // 15
		case 2: comp->vid->regCharHeight = val & 0x1f; break; // 16
		case 3: comp->vid->regLineSSL = val & 0x1f; break;
		case 4: comp->vid->regLineSUR = val & 0x1f; break;
		case 5: comp->vid->regLineSDR = val & 0x1f; break;
		case 6:	comp->reg7C = val & 0xff;
			comp->reg7En = 0;
			break;
		case 7: comp->reg7E(comp->reg7En) = val & 0xff;	// 4 registers for 4 planes
			comp->reg7En++;
			break;
	}
}

// uPD7220 - video(gra)
// a0 rd:gdc status	wr:gdc par
// a2 rd:gdc data	wr:gdc com
// *a4 wr:select displaying plane (0,1)
// *a6 wr:select writing plane (0,1)

// a8,aa,ac,ae: palette registers
// 8bit mode: a8 - cols 3,7 (0bgr.0bgr), aa - cols 2,6, ac - cols 1,5, ae - cols 0,4
// 16bit mode: a8 bit 0..3 = set col number, aa,ac,ae = G,R,B level (bit 2..0) for selected color

// egc: 04A.xxx.0
// kanjirom: 00A.xxx.1

int pc98xx_gra_rd(Computer* comp, int adr) {
	int res = -1;
	adr = (adr >> 1) & 7;
	switch (adr) {
		case 0:		// a0,a2
		case 1: res = upd7220_rd(comp->vid, comp->vid->u7220b, adr); break;
		case 2:		// a4
			res = comp->vid->vidPage & 1;
			break;
		case 3:		// a6
			res = comp->regA6;
			break;
		case 4: break;
		case 5: break;
		case 6: break;
		case 7: break;
	}
	return res;
}

xColor col_conv(int val) {
	xColor col;
	col.b = (val & 0x01) ? 0xa0 : 0x00;
	col.g = (val & 0x04) ? 0xa0 : 0x00;
	col.r = (val & 0x02) ? 0xa0 : 0x00;
	return col;
}

// NOTE: 8col palette is NOT a part of 16col palette
void pc98xx_gra_wr(Computer* comp, int adr, int val) {
	adr = (adr >> 1) & 7;
	switch(adr) {
		case 0:					// a0,a2
		case 1: upd7220_wr(comp->vid, comp->vid->u7220b, adr, val); break;
		case 2:	comp->vid->vidPage = val & 1;	// a4
			break;
		case 3:	comp->regA6 = val;		// a6
			break;
		// palette
		case 4: if (comp->vid->vbuf & 8) {		// a8
				comp->regCol = val & 15;
			} else {
				vid_set_col(comp->vid, 0x17, col_conv(val));
				vid_set_col(comp->vid, 0x13, col_conv(val >> 4));
			}
			break;
		case 5: if (comp->vid->vbuf & 8) {		// aa
				vid_set_green(comp->vid, comp->regCol & 0x0f, ((val & 0x0f) << 4) | (val & 0x0f));;
			} else {
				vid_set_col(comp->vid, 0x15, col_conv(val));
				vid_set_col(comp->vid, 0x11, col_conv(val >> 4));
			}
			break;
		case 6: if (comp->vid->vbuf & 8) {		// ac
				vid_set_red(comp->vid, comp->regCol & 0x0f, ((val & 0x0f) << 4) | (val & 0x0f));
			} else {
				vid_set_col(comp->vid, 0x16, col_conv(val));
				vid_set_col(comp->vid, 0x12, col_conv(val >> 4));
			}
			break;
		case 7: if (comp->vid->vbuf & 8) {		// ae
				vid_set_blue(comp->vid, comp->regCol & 0x0f, ((val & 0x0f) << 4) | (val & 0x0f));
			} else {
				vid_set_col(comp->vid, 0x14, col_conv(val));
				vid_set_col(comp->vid, 0x10, col_conv(val >> 4));
			}
			break;
	}
}

// kanji font
// 0:A1	wr	symbol code 2nd byte
// 1:A3	wr	symbol code 1st byte
// 2:A5	wr	b0..4:line, b5:1=left byte,0=right byte
// 3:A7	--
// 4:A9	rd/wr	symbol data in position chosed by a1,a3,a5
// 5:AB	--
// 6:AD	--
// 7:AF	--

int pc98xx_fnt_rd(Computer* comp, int adr) {
	int res = -1;
	adr = (adr >> 1) & 7;
	switch(adr) {
		case 4:			// a9
			if (comp->fntSH == 0x00) {							// ank
				if (comp->vid->high) {
					adr = 0x800 + ((comp->fntSL << 4) | (comp->fntSH << 12));	// 16 bytes/char
					adr |= (comp->fntLN & 0x0f);
				} else {
					adr = ((comp->fntSL << 3) | (comp->fntSH << 11));		// 8 bytes/char
					adr |= (comp->fntLN & 0x07);
				}
				res = vid_fnt_rd(comp->vid, adr);
			} else if ((comp->fntSH == 0x56) || (comp->fntSH == 0x57)) {
				if (comp->fntSL > 0x1f) {
					adr = get_kcg_ram_adr(comp->fntSH, comp->fntSL, comp->fntLN & 15, !(comp->fntLN & 0x20));
					res = comp->vid->oam[MEM_16K + adr];
				} else {
					res = 0xff;
				}
			} else {
				adr = (comp->fntSH * 0x60) + comp->fntSL + 0x40;	// jis code -> index
				adr = adr << 5;						// 32 bytes/char
				adr |= (comp->fntLN & 0x0f);				// rc4 is ignored, 16 lines only
				if (!(comp->fntLN & 0x20)) adr+=0x10;			// right side (jis chars stored as (16 byte left side, 16 byte right side)
				if (!comp->vid->latch) adr += 0x1000;			// kac mode
				res = vid_fnt_rd(comp->vid, adr);
			}
			break;
	}
	return res;
}

void pc98xx_fnt_wr(Computer* comp, int adr, int val) {
	adr = (adr >> 1) & 7;
	switch (adr) {
		case 0: comp->fntSL = val & 0xff; break;
		case 1: comp->fntSH = val & 0xff; break;
		case 2: comp->fntLN = val & 0x3f; break;
		case 4:
			if ((comp->fntSH == 0x56) && (comp->fntSH == 0x57)) {
				if (comp->fntSL > 0x1f) {
					adr = get_kcg_ram_adr(comp->fntSH, comp->fntSL, comp->fntLN & 15, !(comp->fntLN & 0x20));
					comp->vid->oam[MEM_16K + adr] = val;
				}
			}
			break;
	}
}

// uPD765 - FDC
// 90,92,94,96: 1MB flop (2HD)
// c8,ca,cc,ce: 640MB flop (2DD)

// important note: there is only one internal fdc, it can be switched between 1mb (ports 90+) and 640kb (ports C8+) mode
// if dipsw3-0 = off(1), mode controlled by portBE.bit0 (0:640kb,1:1mb)
// if dipsw3-0 = on(0), mode is fixed by dipsw3-1 (off(1):1mb, on(0):640kb)
// in 1mb mode, use slave.pic.3 and dma.ch2
// in 640kb mode, use slave.pic.2 and dma.ch3

// if sw1-3 = off(1), internal fdd is 1,2, external is 3,4
// if sw1-3 = on(0), internal fdd is 3,4, external is 1,2

/*
// ext = 0 on 9x ports, 1 on Cx ports
int pc98xx_fdc_adr(Computer* comp, int adr, int ext) {
	adr = (adr >> 1) & 3;
	if (ext) adr |= 4;		// external (fdc2)
	if (comp->DIPSW3 & 1) {		// fixed
		if (comp->DIPSW3 & 2) {	// 1mb (int. 90-6)
			adr &= 3;
		} else {		// 640kb (int. c8-e)
			adr |= 4;
		}
	} else if (comp->regBE & 1) {
		adr ^= 4;	// swap int/ext
	}
	return adr;
}
*/

// 90/92/94
int pc98xx_fdc_rd(Computer* comp, int adr) {
	int res = -1;
	adr = (adr >> 1) & 3;
	difIn(comp->dif, adr, &res, 0);
//	printf("FDC1: %X: rd %.4X = %.2X\n", comp->cpu->oldpc + comp->cpu->cs.base, adr, res);
	return res;
}

void pc98xx_fdc_wr(Computer* comp, int adr, int val) {
//	printf("FDC1: %X: wr %.4X, %.2X\n", comp->cpu->oldpc + comp->cpu->cs.base, adr, val);
	adr = (adr >> 1) & 3;
	difOut(comp->dif, adr, val, (comp->regBE & 4));
}

// c8/ca/cc
int pc98xx_fdc2_rd(Computer* comp, int adr) {
	int res = -1;
	adr = (adr >> 1) & 3;
	difIn(comp->dif, adr, &res, 0);
//	printf("FDC2: %X: rd %.4X = %.2X\n", comp->cpu->oldpc + comp->cpu->cs.base, adr, res);
	return res;
}

void pc98xx_fdc2_wr(Computer* comp, int adr, int val) {
//	printf("FDC2: %X: wr %.4X, %.2X\n", comp->cpu->oldpc + comp->cpu->cs.base, adr, val);
	adr = (adr >> 1) & 3;
	difOut(comp->dif, adr, val, 0);
}

// fdc1 dma transfer
int pc98_dma_flp_rd(void* ptr, int* f) {
	DiskIF* dif = ((Computer*)ptr)->dif;
	int res = -1;
	*f = 0;
	if (dif->fdc->dma && dif->fdc->irq && dif->fdc->drq && dif->fdc->dir) {		// dma,execution,data request, to cpu;
		*f = difIn(dif, 1, &res, 0);
	}
	return res;
}

void pc98_dma_flp_wr(int val, void* ptr, int* f) {
	DiskIF* dif = ((Computer*)ptr)->dif;
	*f = 0;
	if (dif->fdc->dma && dif->fdc->irq && dif->fdc->drq && !dif->fdc->dir) {	// dma,execution,data request, from cpu;
		*f = difOut(dif, 1, val, 0);
	}
}

void pc98_dma_flp_tc(void* ptr) {
	DiskIF* dif = ((Computer*)ptr)->dif;
	difTerminal(dif);		// stop current command execution
}

// 51,53,55,57 - 320KB FDD on 8255

void ppi_fdc_wrb(int val, void* comp) {}
void ppi_fdc_wrc(int val, void* comp) {}
int ppi_fdc_rdb(void* comp) {return -1;}
int ppi_fdc_rdc(void* comp) {return -1;}

int pc98xx_f55_rd(Computer* comp, int adr) {
	return -1;
}

void pc98xx_f55_wr(Computer* comp, int adr, int val) {

}

// be: flp flags
// b0: select interface address space: 0-c8/ca/cc/ce (640KB), 1-90/92/94/96 (1MB)
// b1: density for internal fdc (1:1MB / 0:640KB) - set dd/hd
// b2: rd:sw3-0		wr:emton for internal fdc (0:allways flp motor on, 1:controlled by reg94). motor for fdc2 is controlled by regCC
// b3: rd:sw3-1		wr: -
void pc98xx_be_wr(Computer* comp, int adr, int val) {
	comp->regBE = val;
	if (comp->DIPSW3 & 1) {
		fdc_set_hd(comp->dif->fdc, !!(val & 2));
	}
	if (!(val & 4)) {
		comp->dif->fdc->flop[0]->motor = 1;
		comp->dif->fdc->flop[1]->motor = 1;
		comp->dif->fdc->flop[2]->motor = 1;
		comp->dif->fdc->flop[3]->motor = 1;
	}
}

int pc98xx_be_rd(Computer* comp, int adr) {
	int r = comp->regBE & 3;
	if (comp->DIPSW3 & 1) r |= 4;		// auto detect fdd capacity
	if (comp->DIPSW3 & 2) r |= 8;		// 1MB/640KB
	return r;
}

// uPD8255: mouse
// mouse model - PC9872L
// TODO: A3 doesn't matter?
// 7fd9 portA,rd:
//	b0..3	md0..3	data (see 7fdd b5,6)
//	b5	right button
//	b7	left button
// 7fdb portB,rd:
//	b6:sw3-6
//	b1:spdsw	cpu clk (1:10/16MHz, 0:12/20MHz)
// 7fdd control flags:
//	b0:ro:sw1-4	rs232
//	b1:ro:sw1-5	rs232
//	b2:ro:sw3-7	0:x86 cpu, 1:v20/30/40 cpu
//	b3:ro:modsw	0:highres, 1:normal
//	b4:rw:!int	0:enable mouse timer interrupt
//	b5:rw:shl	shl:sxy - data input mode, portA md0..3 (b6:0:x,1:y, b7:0:low4bits,1:high4bits)
//	b6:rw:sxy
//	b7:rw:hc	0->1:clear counter after next read
// 7fdf wr:	1xxxxxxx: wr mode	rd:93?
//		0xxxnnnd: wr flag (111:clear counter, 100:disable int)
int pc98xx_mou_rd(Computer* comp, int adr) {
	int res = 0;
	int v;
	switch((adr >> 1) & 3) {
		case 0: res = 0xa0;				// 7fd9
			if (comp->mouse->lmb) res ^= 0x80;
			if (comp->mouse->rmb) res ^= 0x20;
			v = (comp->regMDD & 0x40) ? comp->regMDY : comp->regMDX;
			if (comp->regMDD & 0x20) v >>= 4;
			res |= (v & 0x0f);
			break;
		case 1:						// 7fdb
			if (comp->DIPSW3 & 0x40) res |= 0x40;
			// b6: cpu speed
			break;
		case 2:						// 7fdd
			if (comp->DIPSW1 & 0x10) res |= 1;
			if (comp->DIPSW1 & 0x20) res |= 2;
			if (comp->DIPSW3 & 0x80) res |= 4;
			res |= 8;	// normal mode
			res |= comp->regMDD & 0xf0;
			break;
		case 3:						// 7fdf (w/o)
			break;
		default:
			break;
	}
	return res;
}

void pc98xx_mou_wr(Computer* comp, int adr, int val) {
	switch((adr >> 1) & 3) {				// 7fdd
		case 2:
			if ((val & 0x80) && !(comp->regMDD & 0x80)) {		// HC 0->1
				comp->mouse->xpos = 0;
				comp->mouse->ypos = 0;
			}
			comp->regMDD = val;
			comp->flgMIE = !(val & 0x10);
			break;
		case 3:						// 7fdf
			if (val & 0x80) {
				// set 8255 mode
			} else if ((val & 0x0e) == 0x08) {	// xxxx100v	v:1-disable int,0-enable
				comp->flgMIE = !(val & 1);
			} else if ((val & 0x0e) == 0x0e) {	// xxxx111v	v:1-clear counter
				if (val & 1) {
					// clear counter
				}
			}
			break;
	}
}

// bff9/b/d/f: mouse interrupt timer
// b0,1:00 - 120Hz
//	01 - 60Hz
//	10 - 30Hz
//	11 - 15Hz
int pc98xx_mint_r(Computer* comp, int adr) {
	return -1;
}

void pc98xx_mint_w(Computer* comp, int adr, int val) {
	switch (val & 3) {
		case 0: comp->regMHz = 120; break;
		case 1: comp->regMHz = 60; break;
		case 2: comp->regMHz = 30; break;
		case 3: comp->regMHz = 15; break;
	}
}

// uPD8251 (uart) - rs232

int pc98xx_rs_rd(Computer* comp, int adr) {
	return -1;
}

void pc98xx_rs_wr(Computer* comp, int adr, int val) {

}

// uPD8255 - printer
// 40 wr data
// 42 rd 1.0.mod.sw1-3.sw1-8.!bsy.sw3-7.0
//	b6,7: system type (00:pc9801, 11:pc9801u, pc98lt/ha, 10:everything else, 01:undef)
//	b5:mod: system clock 0:10MHz, 1:8MHz
//	b4:sw1-3: lcd display used
//	b3:sw1-8: color depth. 1:16col, 0:8col
//	b2:printer !busy
//	b1:current cpu: 1 for V30, 0 for x86 (this is not DIPSW3-7)
//	b0:vf flag (only 9801vf,9801u - builtin 2dd fdc)
// 44 rw pstb.0.0.0.0.0.0.0
// 46 rd 82
// 46 wr 8255 control word/mode
//	b7:!pstb

int pc98xx_prn_rd(Computer* comp, int adr) {
	int res = 0;
	switch ((adr >> 1) & 3) {
		case 0: break;
		case 1: res = 0x84;
			if (comp->DIPSW1 & 0x08) res |= 0x10;
			if (comp->DIPSW1 & 0x80) res |= 0x08;
			if (comp->cpu->type == CPU_V30) res |= 0x02;
			break;
		case 2: break;
		case 3: res = 0x82;
			break;
	}
	return res;
}

void pc98xx_prn_wr(Computer* comp, int adr, int val) {
	switch ((adr >> 1) & 3) {
		case 0:		// printer data
			break;
		case 2:		// b7:pstb
			break;
		case 3:		// 0E:pstb on, 0F:pstb off
			break;
	}
}

// c0,c2,c4,c6 - ODA printer interface board

int pc98xx_c0_rd(Computer* comp, int adr) {
	return -1;
}

void pc98xx_c0_wr(Computer* comp, int adr, int val) {

}

// 80,82 - HDD controller (SASI:uPD7261)
// cpu.a1 = ctrl.a0

void pc98xx_hdd_wr(Computer* comp, int adr, int val) {
	ideOut(comp->ide, adr, val ,0);
//	printf("%X hdd wr %.2X,%.2X\n",comp->cpu->cs.base+comp->cpu->oldpc,adr,val);
}

int pc98xx_hdd_rd(Computer* comp, int adr) {
	int res = -1;
	ideIn(comp->ide, adr, &res, 0);
//	printf("%X hdd rd %.2X = %.2X\n",comp->cpu->cs.base+comp->cpu->oldpc,adr,res);
	return res;
}

int pc98_dma_hdd_rd(void* p, int* f) {
	Computer* comp = p;
	int r = -1;
	if (comp->flgHDR) {
		*f = ideIn(comp->ide, 0x80, &r, 0);
	} else {		// not ready yet
		*f = 0;
	}
	return r;
}

void pc98_dma_hdd_wr(int v, void* p, int* f) {
	Computer* comp = p;
	if (comp->flgHDW) {
		*f = ideOut(comp->ide, 0x80, v, 0);
	} else {
		*f = 0;
	}
}

void pc98_dma_hdd_tc(void* p) {
	Computer* comp = p;
	comp->flgHDR = 0;
	comp->flgHDW = 0;
	ide_tc(comp->ide);
}

// fm sound (Yamaha 2203)
// 188: reg.adr/status
// 18a: data
// ^^^ b1 is inverted ym2203 a0
// in ts b14:port select (1:adr, 0:data)
// reg0E: b0-up, b1-down, b2-left, b3-right, b4-butA, b5-butB -> joystick inputs
//	b6-irst1, b7-irst0: ym2203 interrupt select
// reg0F: ...

int snd_ext_rd(int a, void* p) {
	Computer* comp = p;
	int r = 0xff;
	if (!(a & 1)) {
		// reg 0E
		// c0 - slave.int4
		// 80 - slave.int2 (busy, fdc)
		// 40 - slave.int5
		// 00 - master.int2 (busy, vsync)
		r = 0xc0;
		if (comp->joy->state & XJ_UP) r |= 1;
		if (comp->joy->state & XJ_DOWN) r |= 2;
		if (comp->joy->state & XJ_LEFT) r |= 4;
		if (comp->joy->state & XJ_RIGHT) r |= 8;
		if (comp->joy->state & XJ_FIRE) r |= 16;
		if (comp->joy->state & XJ_BUT2) r |= 32;
		r ^= 0x3f;	// inverted (0:on, 1:off)
	}
	return r;
}

void snd_ext_wr(int a, int d, void* p) {
	Computer* comp = p;
	if (a & 1) {
		comp->regSND15 = d;
	}
}

void pc98xx_snd_wr(Computer* comp, int adr, int val) {
	tsOut(comp->ts, (adr ^ 2) << 13, val);
}

int pc98xx_snd_rd(Computer* comp, int adr) {
	return tsIn(comp->ts, (adr ^ 2) << 13);
}

// sound board config
int pc98xx_scf_rd(Computer* comp, int adr) {
	return 0x20;
}

// cpu control

void pc98xx_cpu_wr(Computer* comp, int adr, int val) {
	adr = (adr >> 1) & 3;
	switch (adr) {
		// f0: set current cpu (if multiple present) and reset. b0:1-v30, 0-x86
		case 0: cpu_reset(comp->cpu);
			// comp_brk(comp, -1);
			break;
		// 286+: off A20 mask
		case 1: comp->flgA20 = 0; break;
		case 2: // pc9801DA only (DMA control)
			break;
		case 3: // 386+ A20 control
			break;
	}
}

int pc98xx_cpu_rd(Computer* comp, int adr) {
	int r = -1;
	adr = (adr >> 1) & 3;
	switch (adr) {
		case 0: break;
		case 1: r = comp->flgA20; break;	// A20 line state
		case 2: break;
		case 3: break;
	}

	return r;
}

// nmi flipflop (A1):
void pc98xx_nmi_wr(Computer* comp, int adr, int val) {
	comp->flgNMI = !!(adr & 2);
}

// rompage switcher
// 43D	bit1: 1-IPL(bios), 2-ITL(bootloader)
void pc98xx_43d_wr(Computer* comp, int adr, int val) {
	comp->flgRomIPL = !!(val & 2);
	pc98xx_mem_map(comp);
}

// deBUG
int pc98xx_dbg_rd(Computer* comp, int adr) {
	printf("pc98xx: ird %X\n", adr);
#if ISDEBUG
//	comp_irq(IRQ_PANIC, comp);
#endif
	return 0x00;
}

void pc98xx_dbg_wr(Computer* comp, int adr, int val) {
	printf("pc98xx: iwr %X, %X\n", adr, val);
#if ISDEBUG
//	comp_irq(IRQ_PANIC, comp);
#endif
}

// TODO: fill this table
// ports from 'pc9801 programmers bible'
// NOTE: run with --panic argument to exit on unknown i/o address
// 439 - DMA access [PC98XA on i80286]
// 43b - ?
// 43d - switch rom pages (12 - IPL,bios; 10 - ITF,bootloader)
// 43f - switch VMem pages (9801VM+)
// 461 - ram window maping. [0x80000-0x9ffff - address bits 23-17 replaced with value bits 7-1]
// 463
// 465
// 467 wr: b1 = highres mode [undocumented]
// NOTE: check this:
// 000..3FF is copies of 00..FF
// 400..FFF is copies of 000..3FF for ext.devices
// 1000..FFFF is copies of 000..FFF
xPort pc98xx_io_map[] = {
	{0xcf1, 0x000, 2, 2, 2, pc98xx_pic_rd,	pc98xx_pic_wr},		// 00,02,08,0a PIC, b3:slave, b1:A0
	{0xce1, 0x001, 2, 2, 2, pc98xx_dma_rd,	pc98xx_dma_wr},		// upd8237, dma controller
	{0xcf1, 0x020, 2, 2, 2, NULL,		pc98xx_rtc_wr},		// 20: upd4990,rtc
	{0xcf1, 0x021, 2, 2, 2, pc98xx_dma_rd,	pc98xx_dma_wr},		// 21,23,25,27: dma bank
	{0xcf1, 0x030, 2, 2, 2, pc98xx_rs_rd,	pc98xx_rs_wr},		// 30,32: rs232 on upd8251
	{0xcf1, 0x031, 2, 2, 2, pc98xx_sys_rd,	pc98xx_sys_wr},		// 31,33,35,37: system ports on upd8255
	{0xcf1, 0x040, 2, 2, 2, pc98xx_prn_rd,	pc98xx_prn_wr},		// 40,42,44,46: printer on upd8255
	{0xcf1, 0x041, 2, 2, 2, pc98xx_kbd_rd,	pc98xx_kbd_wr},		// 41,43: keyboard on upd8251
	{0xcf1, 0x050, 2, 2, 2, NULL,		pc98xx_nmi_wr},		// 50,52: NMI controller: wr:A1 = nmi on/off
	{0xcf1, 0x051, 2, 2, 2, pc98xx_f55_rd,	pc98xx_f55_wr},		// 51,53,55,57: 320KB FDD controller on 8255
	{0xcf1, 0x060, 2, 2, 2, pc98xx_gdc_rd,	pc98xx_gdc_wr},		// 60,62:text 7220, 64,66,68,6a,6c,6e: crtc
	{0xcf1, 0x070, 2, 2, 2, pc98xx_crt_rd,	pc98xx_crt_wr},		// 70,72,74,76,78,7a,7c,7e: crtc, grcg
	{0xcf1, 0x071, 2, 2, 2, pc98xx_pit_rd,	pc98xx_pit_wr},		// 71,73,75,77: PIT on upd8253
	{0x0fd, 0x080, 2, 2, 2, pc98xx_hdd_rd,	pc98xx_hdd_wr},		// 80,82: hard disk inerface

	{0x1f9, 0x188, 2, 2, 2, pc98xx_snd_rd,	pc98xx_snd_wr},		// 188,18a - ym2203 (not presend in older models)
	{0x3f9, 0x288, 2, 2, 2, pc98xx_snd_rd,	pc98xx_snd_wr},		// 288,28a (same?)
	{0xffff,0xa460,2, 2, 2, pc98xx_scf_rd,	NULL},			// a460: sound board config

//	{0x0f9, 0x089, 2, 2, 2, NULL,		NULL},			// 89,8b,8d,8f: network interface
	{0x0f1, 0x090, 2, 2, 2, pc98xx_fdc_rd,	pc98xx_fdc_wr},		// 90,92,94,96 + (copy:98,9a,9c,9e): hd fdd on upd765
//	{0x0f9, 0x091, 2, 2, 2, NULL,		NULL},			// 91,93,95,97: tape interface (uart,8251)
//	{0x0fd, 0x099, 2, 2, 2, NULL,		NULL},			// 99,9b: gp-ib switch
//	{0x0ff, 0x09f, 2, 2, 2, NULL,		NULL},			// 9f: 68000 board
	{0xcf1, 0x0a0, 2, 2, 2, pc98xx_gra_rd,	pc98xx_gra_wr},		// a0,a2,a4,a6,a8,aa,ac,ae: graphic video upd7220a
//	{0xcf1, 0x1a0, 2, 2, 2, NULL,		NULL},			// ecg
//	{0xff1, 0x9a0, 2, 2, 2, NULL,		NULL},			// graphic control
	{0xcf1, 0x0a1, 2, 2, 2, pc98xx_fnt_rd,	pc98xx_fnt_wr},		// a1,a3,a5,a9:kanjirom
	{0x0ff, 0x0be, 2, 2, 2, pc98xx_be_rd,	pc98xx_be_wr},		// be: fdd capacity, sw3-0, sw3-1 read
//	{0x0f0, 0x0b0, 2, 2, 2, NULL,		NULL},			// b0..bf: communication controller / rs232 expansion interface; 0xbe: fdd switcher
	{0x0f9, 0x0c0, 2, 2, 2, pc98xx_c0_rd,	pc98xx_c0_wr},		// c0,c2,c4,c6: oda printer board on 8255 [reserved]
	{0x0f9, 0x0c8, 2, 2, 2, pc98xx_fdc2_rd,	pc98xx_fdc2_wr},	// c8,ca,cc,ce: dd fdd on upd765
//	{0x0f1, 0x0c1, 2, 2, 2, NULL,		NULL},			// gp-ib on upd7210
	{0xfff9,0x7fd9,2, 2, 2, pc98xx_mou_rd,	pc98xx_mou_wr},		// 7fd9/b/d/f: mouse controller on upd8255
//	{0xfffb,0x3fdb,2, 2, 2, NULL,		NULL},			// 3fdb/f: upd8253 (timer for beeper)
	{0xffff,0xbfdb,2, 2, 2, pc98xx_mint_r,	pc98xx_mint_w},		// bfdb: mouse interrupt timer
	{0xcf9, 0x0f0, 2, 2, 2, pc98xx_cpu_rd,	pc98xx_cpu_wr},		// f0,f2,f4,f6: cpu control
//	{0xcf8, 0x0f8, 2, 2, 2, NULL,		NULL},			// f8..ff: ndp (x87)
	{0xcff, 0x43d, 2, 2, 2, NULL,		pc98xx_43d_wr},		// 43d - switch rom pages
	{0x000, 0x000, 2, 2, 2, pc98xx_dbg_rd,	pc98xx_dbg_wr}
};

int pc98xx_iord(Computer* comp, int adr) {
	return hwIn(pc98xx_io_map, comp, adr);
}

void pc98xx_iowr(Computer* comp, int adr, int val) {
	hwOut(pc98xx_io_map, comp, adr, val, 0);
}

int pc98xx_mrd(Computer* comp, int adr, int m1) {
	if (comp->flgA20) adr &= ~(1 << 20);
	return memRd(comp->mem, adr);
}

void pc98xx_mwr(Computer* comp, int adr, int val) {
	if (comp->flgA20) adr &= ~(1 << 20);
	memWr(comp->mem, adr, val);
}

// cpu: get int vector from pic
int pc98xx_ack(Computer* comp) {
	int t = pic_ack(comp->mpic);
	if (t < 0) t = pic_ack(comp->spic);
//	printf("ack %X\n", t);
	return t;
}

// new info:
// timer: master.irq0 (int 08)
// keyboard: master.irq1 (int 09)
// vsync: master.irq2 (int 0a)
// rs232: master.irq4 (int 0c)
// slave pic: master.irq7
// printer: slave.irq0 (int 10h)
// sasi: salve.irq1 (int 11h)
// fdc (640KB): slave.irq2 (int 12h)
// fdc (1MB): slave.irq3 (int 13h)
// fm: slave.irq4 (int 14h)
// mouse: slave.irq5 (normal mode, int 15h)
// fpu: slave.irq6 (int 16h)
// GND: slave.irq7
// external devices: all others (master.3,5,6; slave.1,4,5)
void pc98xx_irq(Computer* comp, int id) {
	switch(id) {
		case IRQ_PIT_CH0:		// ch0: interval (master pic int0 -> cpu int8)
			pic_int(comp->mpic, 0);
			break;
		case IRQ_PIT_CH1: break;	// ch1: speaker NOTE:9801/E/F/M for memory refresh
		case IRQ_PIT_CH2: break;	// ch2: rs232 timer
		case IRQ_MASTER_PIC:
			comp->cpu->intrq |= 1; break;		// V30_INT | I286_INT
			break;
		case IRQ_SLAVE_PIC:		// slave pic is connected to int7 of master pic
			pic_int(comp->mpic, 7);
			break;
		case IRQ_VID_VBLANK:		// VBlank: if !flgVSync, master PIC interrupt #2
			if (!comp->flgVSync) {
				pic_int(comp->mpic, 2);
				comp->flgVSync = 1;
			}
			break;
		case IRQ_KBD_DATA:
		case IRQ_KBD_ACK:		// kbd data is ready
			uart_ready(comp->uart);
			break;
		case IRQ_UART_0: pic_int(comp->mpic, 1); break;			// kbd uart int
		case IRQ_FDC: pic_int(comp->spic, comp->dif->fdc->hd ? 3 : 2); break;
		case IRQ_FDC_RD: dma_ch_transfer(&comp->dma1->ch[comp->dif->fdc->hd ? 2 : 3], comp->dma1->ptr); break;
		case IRQ_FDC_WR: dma_ch_transfer(&comp->dma1->ch[comp->dif->fdc->hd ? 2 : 3], comp->dma1->ptr); break;
		case IRQ_SND_TIMER:
			// see regSND14 b7,6
			pic_int(comp->spic, 4);		// slave.irq4 when (ym2203.reg0E & C0 == C0)
			break;
		case IRQ_SASI: pic_int(comp->spic, 1); break;
		case IRQ_SASI_DMAR: comp->flgHDR = 1; break;
		case IRQ_SASI_DMAW: comp->flgHDW = 1; break;
	}
}

void pc98xx_sync(Computer* comp, int ns) {
	difSync(comp->dif, ns);			// fdc
	pit_sync(comp->pit, ns);		// timers
	uart_sync(comp->uart, ns);		// kbd
	dma_sync(comp->dma1, ns);		// dma
	tsSync(comp->ts, ns);			// ym2203
	// mouse interrupt (if enabled)
	if (comp->flgMIE) {
		comp->mouse->ns -= ns;
		if (comp->mouse->ns < 0) {
			comp->mouse->ns += 1e9/comp->regMHz;		// TODO: bfdb b0,1 defines freq
			comp->regMDX = comp->mouse->xdelta;
			comp->regMDY = comp->mouse->ydelta;
			comp->mouse->xdelta = 0;
			comp->mouse->ydelta = 0;
			pic_int(comp->spic, 5);				// slave.irq5, mouse int
		}
	}
}

// kbd uart: 19200bps = 2400Bps
// dma0,3 : external?
// dma1: timer
// dma2: internal fdc
// TODO: PIT speed is 1/2 for 5MHz cpu (~407 ns), 1/4 for 8 or 10MHz (500 or 407ns)
void pc98xx_init(Computer* comp) {
	// 8255, system ports
	ppi_set_cb(comp->ppi, comp, pc98xx_ppia_rd, pc98xx_ppia_wr, pc98xx_ppib_rd, pc98xx_ppib_wr, pc98xx_ppic_rd, pc98xx_ppich_wr, pc98xx_ppic_rd, pc98xx_ppicl_wr);
	// 8255, fdc (old one, do we need this?)
	ppi_set_cb(comp->ppib, comp, NULL, NULL, ppi_fdc_rdb, ppi_fdc_wrb, ppi_fdc_rdc, ppi_fdc_wrc, ppi_fdc_rdc, ppi_fdc_wrc);
	// keyboard uart
	uart_set_type(comp->uart, UPD_8251);
	uart_set_rate(comp->uart, 100);
	uart_set_irq(comp->uart, IRQ_UART_0);
	uart_set_dev(comp->uart, uart_kbd_rd, uart_kbd_wr, comp->keyb);
	// keyboard/mouse
	kbd_set_type(comp->keyb, KBD_NEC98XX);
	comp->regMHz = 15;
	// fdc
	comp->dif->fdc->upd = 1;
	dif_align_flps(comp->dif, comp->dif->fdc, 0, 1, 2, 3);
	flp_set_hd(comp->dif->flp[0], 1);
	flp_set_hd(comp->dif->flp[1], 1);
	flp_set_hd(comp->dif->flp[2], 1);
	flp_set_hd(comp->dif->flp[3], 1);
	// pit
	pit_set_frq(comp->pit, 2.4576);
	// pic
	comp->mpic->spen = 1;
	comp->spic->spen = 0;
	// dma
	dma_set_cb(comp->dma1, pc98_dma_mrd, pc98_dma_mwr);					// mrd/mwr callbacks
	dma_set_chan(comp->dma1, 0, pc98_dma_hdd_rd, pc98_dma_hdd_wr, pc98_dma_hdd_tc);
	dma_set_chan(comp->dma1, 2, pc98_dma_flp_rd, pc98_dma_flp_wr, pc98_dma_flp_tc);		// ch2: 1mb fdc
	dma_set_chan(comp->dma1, 3, pc98_dma_flp_rd, pc98_dma_flp_wr, pc98_dma_flp_tc);		// ch3: 640kb fdc (same one)
	comp->dma1->ch[1].blk = 1;
	comp->dma1->ch[2].blk = 1;
	comp->dma1->ch[3].blk = 1;
	// ym2203
	chip_set_xdev(comp->ts->chipA, snd_ext_rd, snd_ext_wr, comp);		// reg 14/15 reads
}

sndPair pc98xx_vol(Computer* comp, sndVolume* vol) {
	sndPair v;
	// ym2203
	v = tsGetVolume(comp->ts);
	v.left = v.left * vol->ay / 100.0;
	v.right = v.right * vol->ay / 100.0;
	return v;
}

void pc98xx_keyp(Computer* comp, keyEntry* kent) {
	kbd_press(comp->keyb, kent);
}

void pc98xx_keyr(Computer* comp, keyEntry* kent) {
	kbd_release(comp->keyb, kent);
}

static vLayout pc98xxLay = {{720,412},{0,0},{80,12},{640,400},{0,0},1};		// check

xPortDsc pc98_ports[] = {
	{0xbe, REG_BYTE, offsetof(Computer, regBE)},
	{0x7c, REG_BYTE, offsetof(Computer, reg7C)},
	{-1, 0, 0}
};

HardWare p98_hw_core = {HW_PC9801,HWG_PC98XX,"PC-9801","NEC PC9801 (in progress)",16,MEM_1M,1.0,&pc98xxLay,20,pc98_ports,
			pc98xx_init,pc98xx_mem_map,pc98xx_iowr,pc98xx_iord,pc98xx_mrd,pc98xx_mwr,pc98xx_irq,pc98xx_ack,pc98xx_reset,pc98xx_sync,pc98xx_keyp,pc98xx_keyr,pc98xx_vol};
