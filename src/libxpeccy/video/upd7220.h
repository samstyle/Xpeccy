#pragma once

#define	regCharHeight	reg[0]
#define regCharBegin	reg[1]
#define regCharEnd	reg[2]
#define regLineSUR	reg[3]
#define regLineSDR	reg[4]
#define regLineSSL	reg[5]

typedef struct {
	unsigned char data[32];
	int pos;	// =0 on sending command, +1 each writing in fifo
	int cnt;	// count of remaining parameters, countdown
	int queue;	// +1 each writing in fifo, -1 each line(?) when >0; 16 = fifo full, 0 = fifo empty
} x7220buf;

enum {
	UPD7220_NONE = 0,
	UPD7220_TEXT,
	UPD7220_GRAF,
	UPD7220_MIX
};

typedef struct {
	unsigned off:1;		// don't display
	unsigned master:1;	// is master
	unsigned linedbl:1;
	int mode;		// none/txt/grf/mix
	x7220buf inbuf;		// command [0]=com, [1+]=params
	x7220buf outbuf;	// answer
	unsigned char pram[16];	// parameter/window ram
	int dad;
	int aw;			// active display words
	int pitch;		// line size (words)
	int cl;			// char line (inside text line)
	int al;
	int ls;			// line height (in raster lines)
	int lc;			// lines count (txt: inc every 16 raster lines, grf: inc every ls lines)
	struct {
		unsigned show:1;
		unsigned blink:1;
		int start;
		int end;
		int ead;
		int brate;
	} crs;
	struct {
		unsigned grf:1;
		unsigned slow:1;
		unsigned fast:1;
		int n;
		int sad;
		int len;
		int lcnt;
	} zone;
} upd7220;

upd7220* upd7220_create();
void upd7220_destroy(upd7220*);

#include "video.h"

int upd7220_rd(Video*, upd7220*, int);
void upd7220_wr(Video*, upd7220*, int, int);
void upd7220_reset(Video*, upd7220*);

void upd7220_frame(Video*);
void upd7220_line(Video*);
void upd7220_dot(Video*);
