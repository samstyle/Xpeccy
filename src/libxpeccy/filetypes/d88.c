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
	int c;
	int spt,cnt;
	int disksz;
	int len;
	int i;
	size_t ds_pos;
	if (file) {
		ds_pos = ftell(file);
		fseek(file, 0x1a, SEEK_SET);
		c = fgetc(file);
		flp->protect = !!(c & 0x10);
		c = fgetc(file);
		disksz = fgeti(file);
		size_t pos;
		Sector trkImg[256];
		flp_set_hd(flp, 1);
		for (i = 0; i < 160; i++) {
			c = fgeti(file);
			pos = ftell(file);
			if (c != 0) {
				fseek(file, ds_pos + c, SEEK_SET);	// track data pos
				cnt = 0;
				do {
					trkImg[cnt].trk = fgetc(file) & 0xff;
					trkImg[cnt].head = fgetc(file) & 0xff;
					trkImg[cnt].sec = fgetc(file) & 0xff;
					trkImg[cnt].sz = fgetc(file) & 0xff;
					spt = fgetw(file);
					fgetc(file);	// b6:mfm
					trkImg[cnt].type = (fgetc(file) & 0x10) ? 0xf8 : 0xfb;		// sector data marker (deleted/normal)
					fseek(file, 6, SEEK_CUR);
					len = fgetw(file);		// data size
					if (len > 0x1800) {
						fseek(file, len, SEEK_SET);
						memset(trkImg[cnt].data, 0x00, 0x1800);
					} else {
						fread(trkImg[cnt].data, len, 1, file);
					}
					cnt++;
				} while (cnt < spt);
				diskFormTrack(flp, (trkImg[0].trk << 1) | (trkImg[0].head & 1), trkImg, spt);
				fseek(file, pos, SEEK_SET);		// return to tracks offset table
			}
		}
		fclose(file);
		flp_eject(flp);
		flp_insert(flp, name);
	} else {
		res = ERR_CANT_OPEN;
	}
	return res;
}
