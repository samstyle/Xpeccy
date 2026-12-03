// https://wiki.osdev.org/PIC
// http://www.brokenthorn.com/Resources/OSDevPic.html

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "i8259_pic.h"

PIC* pic_create(int m, cbirq ci, void* p) {
	PIC* pic = (PIC*)malloc(sizeof(PIC));
	if (pic) {
		memset(pic, 0, sizeof(PIC));
		pic->master = m ? 1 : 0;
		pic->xirq = ci;
		pic->xptr = p;
	}
	return pic;
}

void pic_destroy(PIC* pic) {
	free(pic);
}

void pic_reset(PIC* pic) {
	pic->irr = 0;
	pic->imr = 0xff;
	pic->isr = 0;
	pic->rot = 0;
	pic->pri = 0;
}

// TODO: check irr bit and emit irq only if corresponding isr bit is 0
int pic_check_irr(PIC* pic) {
	int msk;
	int res = 0;
	int work = 1;
	int lin;
	for (int n = 0; work && (n < 8); n++) {
		lin = (pic->pri + n) & 7;
		msk = 1 << lin;
			if (pic->isr & msk) {			// meet already served line, don't check remained lines with lower priority
				work = 0;
			} else if (pic->irr & msk) {		// input signal present
				if (!(pic->imr & msk)) {	// not masked
					pic->num = lin;
					pic->isr |= msk;
					// pic->irr &= ~msk;		// NOTE: irr must be active until eoi
					if (pic->master && (pic->icw3 & msk)) {		// slave pic on this line
						pic->vec = -1;
					} else {
						pic->vec = (pic->icw2 & 0xf8) | lin;
					}
					pic->xirq(pic->master ? IRQ_MASTER_PIC : IRQ_SLAVE_PIC, pic->xptr);
					res = 1;
					work = 0;
				}
			}
	}
	return res;
}

int pic_int(PIC* pic, int num) {
	int mask = (1 << (num & 7));
	mask &= ~pic->imr;		// 0=masked
	pic->irr |= mask;
	if (!mask) return 0;
	return pic_check_irr(pic);
}

void pic_rotate(PIC* pic, int n) {
	pic->pri = (n + 1) & 7;
}

// It should be noted that an ISR bit that is masked by an
// IMR bit will not be cleared by a non-specific EOI if
// the 8259A is in the Special Mask Mode.
void pic_eoi(PIC* pic, int num) {
	if (num < 0) {			// find served line with top priority
		num = -1;
		while ((num < 8) && !(pic->isr & (1 << ((num + pic->pri) & 7)))) {
			num++;
		}
		if (num < 8) {
			num = (num + pic->pri) & 7;
		}
	}
	if (num < 8) {
		if (!pic->smm || !(pic->imr & (1 << num))) {	// not in special mask mode or not masked
			pic->isr &= ~(1 << num);
		}
		pic->irr &= ~(1 << num);
		pic_check_irr(pic);
	}
}

// TODO: return vector for int with hightst priority and isr=1
int pic_ack(PIC* pic) {
	if ((pic->icw4 & 2) && pic->master) {		// automatic eoi
		pic_eoi(pic, pic->num);
		if (pic->rot) pic_rotate(pic, pic->num);	// rotate priority (set num+1 as top prior)
	}
	return pic->vec;
}

// rd/wr

void pic_wr(PIC* pic, int adr, int data) {
	if (adr & 1) {		// wr data
		switch(pic->mode) {
			case PIC_OCWX:
				pic->imr = data & 0xff;
				// TODO: if active irr unmasked, it will acknowledged
				pic_check_irr(pic);
				break;
			case PIC_ICW2:
				pic->icw2 = data & 0xff;
				if (data & 2) {
					pic->icw3 = 0;
					pic->mode = (pic->icw1 & 1) ? PIC_ICW4 : PIC_OCWX;
				} else {
					pic->mode = PIC_ICW3;
				}
				break;
			case PIC_ICW3:
				pic->icw3 = data & 0xff;
				pic->mode = (pic->icw1 & 1) ? PIC_ICW4 : PIC_OCWX;
				break;
			case PIC_ICW4:
				pic->icw4 = data & 0xff;
				pic->mode = PIC_OCWX;
				break;
		}
	} else {		// wr command
		if (data & 0x10) {		// init
			pic->icw1 = data & 0xff;
			pic->mode = PIC_ICW2;
		} else if (data & 0x08) {	// ocw3 (example: 0b = 00001011)
			pic->ocw3 = data & 0xff;
			if (data & 0x40) {
				pic->smm = !!(data & 0x20);
			}
		} else {			// ocw2 (example: 20)
			pic->ocw2 = data & 0xff;
			switch (data & 0xe0) {
				case 0x00: pic->rot = 0; break;			// rotate in auto mode (clear)
				case 0x20: pic_eoi(pic, -1); break;		// non-specific eoi (top priority)
				case 0x40: break;				// no operation
				case 0x60: pic_eoi(pic, data & 7); break;	// specific eoi (b0..2 = line)
				case 0x80: pic->rot = 1; break;			// rotate in auto mode (set)
				case 0xa0: pic_eoi(pic, -1);			// non-specific eoi + rotate
					pic_rotate(pic, pic->num);
					break;
				case 0xc0: pic->pri = data & 7; break;		// set priority (b0..2 = number)
				case 0xe0: pic_eoi(pic, data & 7);		// specific eoi + rotate
					pic_rotate(pic, pic->num);
					break;
			}
		}
	}
}

int pic_rd(PIC* pic, int adr) {
	int res = -1;
	if (adr & 1) {	// rd data (imr)
		res = pic->imr;
	} else {	// rd command
		if (pic->mode == PIC_OCWX) {
			if (pic->ocw3 & 2) {
				res = (pic->ocw3 & 1) ? pic->isr : pic->irr;
				pic->ocw2 ^= 2;
			}
		}
	}
	return res;
}
