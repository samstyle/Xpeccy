// https://wiki.osdev.org/PIC
// http://www.brokenthorn.com/Resources/OSDevPic.html

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "i8259_pic.h"

PIC* pic_create(int n, cbirq ci, void* p) {
	PIC* pic = (PIC*)malloc(sizeof(PIC));
	if (pic) {
		memset(pic, 0, sizeof(PIC));
		pic->irqn = n;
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
	pic->icw1 = 0;
	pic->icw2 = 0;
	pic->icw3 = 0;
	pic->icw4 = 0;
	pic->master = (pic->icw4 & 8) ? !!(pic->icw4 & 4) : pic->spen;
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
				// but if it is nested input...
				if ((pic->icw3 & msk) && !(pic->imr & msk)) {
					pic->num = lin;
					pic->xirq(pic->irqn, pic->xptr);
					res = 1;
				}
				work = 0;
			} else if (pic->irr & msk) {		// input signal present
				if (!(pic->imr & msk)) {	// not masked
					pic->num = lin;
					if ((pic->icw4 & 4) && pic->master) {		// slave pic on this line (master only)
						pic->vec = -1;
					} else {
						pic->vec = (pic->icw2 & 0xf8) | lin;
					}
					pic->xirq(pic->irqn, pic->xptr);
					res = 1;
					work = 0;
				}
			}
	}
	return res;
}

// TODO: every irr input signal must be active while emiter don't reset it, even if masked by imr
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

int pic_get_line(PIC* pic) {
	int num = 0;
	while ((num < 8) && !(pic->isr & (1 << ((num + pic->pri) & 7)))) {
		num++;
	}
	return (num < 8) ? ((num + pic->pri) & 7) : 8;
}

// It should be noted that an ISR bit that is masked by an
// IMR bit will not be cleared by a non-specific EOI if
// the 8259A is in the Special Mask Mode.
void pic_eoi(PIC* pic, int num) {
	if (num < 0) {			// find served line with top priority
		num = pic_get_line(pic);
	}
	if (num < 8) {
		if (!pic->smm || !(pic->imr & (1 << num))) {	// not in special mask mode or not masked
			pic->isr &= ~(1 << num);
		}
		pic_check_irr(pic);				// check next int
	}
}

// TODO: return vector for int with hightst priority and isr=1
// INTA: 0 -> irr bit -> isr bit
int pic_ack(PIC* pic) {
	if (pic->imr & (1 << pic->num)) return -1;
	// move irr bit to isr
	pic->irr &= ~(1 << pic->num);
	pic->isr |= (1 << pic->num);
	// BUUUUUT find isr bit with highest priority
	int n = pic_get_line(pic);
	if (n > 7) return -1;			// not found
	if (pic->icw4 & 2) {		// automatic eoi
		pic_eoi(pic, n);
		if (pic->rot) pic_rotate(pic, n);	// rotate priority (set num+1 as top prior)
	}
	if (pic->master && (pic->icw3 & (1 << n))) {
		return -1;	// slave (master only)
	}
	return (pic->icw2 & 0xf8) | (n & 7);
}

// rd/wr

void pic_wr(PIC* pic, int adr, int data) {
	if (adr & 1) {		// wr data
		switch(pic->mode) {
			case PIC_OCWX:
				pic->imr = data & 0xff;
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
				pic->master = (pic->icw4 & 8) ? !!(pic->icw4 & 4) : pic->spen;
				pic->mode = PIC_OCWX;
				break;
		}
	} else {		// wr command
		if (data & 0x10) {		// init
			pic_reset(pic);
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
