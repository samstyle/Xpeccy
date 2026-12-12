#include "filetypes.h"

// d88 can contains multiple disks
// disk header:
// +00	16	disk name
// +10	1	0x00
// +11	9	reserved (0x00)
// +1A	1	b4 = write protected
// +1B	1	media flag (00-2D, 10-2DD, 20-2HD)
// +1C	4	disk size (including headers)
// +20	4*164	tracks offset (0 - unformatted, absent)
// +2a0(2b0)	{tracks}

// track data = multiple sectors

// +00	4	C,H,S,N
// +04	2	sectors/track
// +06	1	b6:DD (mfm)
// +07	1	b4:deleted data flag
// +08	1	FDC status code (00:normal)
// +09	5	reserved (0x00)
// +0E	2	sector data size
// +10	[+0E]	sector data

int loadD88(Computer* comp, const char* name, int drv) {
	int res = ERR_OK;
	FILE* file = fopen(name, "rb");
	Floppy* flp = comp->dif->flp[drv & 3];
	int c,h,s,n;
	int spt;
	int disksz;
	size_t ds_pos;
	if (file) {
		ds_pos = ftell(file);
		fseek(file, 0x1a, SEEK_SET);
		c = fgetc(file);
		flp->protect = !!(c & 0x10);
		c = fgetc(file);
		disksz = fgeti(file);
		size_t pos;
		for (int i = 0; i < 160; i++) {
			pos = ftell(file);
			c = fgeti(file);
			fseek(file, ds_pos + c, SEEK_SET);	// track data pos
			c = fgetc(file) & 0xff;
			h = fgetc(file) & 0xff;
			s = fgetc(file) & 0xff;
			n = fgetc(file) & 0xff;
			spt = fgetw(file);


		}
		fclose(file);
		flp_eject(flp);
		flp_insert(flp, name);
	} else {
		res = ERR_CANT_OPEN;
	}
	return res;
}
