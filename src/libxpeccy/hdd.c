#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "hdd.h"
#include "filetypes/filetypes.h"

/* ABOUNT INTRQ:
On PIO transfers, INTRQ is asserted at the beginning of each data block to be
transferred. A data block is typically a single sector, except when declared
otherwise by use of the Set Multiple command. An exception occurs on Format
Track, Write Sector(s), Write Buffer and Write Long commands - INTRQ shall not
be asserted at the beginning of the first data block to be transferred.
On DMA transfers, INTRQ is asserted only once, after the command has
completed.
*/

// overall

void copyStringToBuffer(unsigned char* dst, const char* src, int len) {
	while (len > 1) {
		*(dst+1) = *(src);
		*(dst) = *(src+1);
		dst += 2;
		src += 2;
		len -= 2;
	}
}

// ATA device

ATADev* ataCreate(int tp, cbirq cb, void* p, int id) {
	ATADev* ata = (ATADev*)malloc(sizeof(ATADev));
	memset(ata,0x00,sizeof(ATADev));
	ata->type = tp;
	ata->pass.cyls = 1024;
	ata->pass.hds = 16;
	ata->pass.vol = 1;
	ata->pass.bps = 512 * ata->pass.vol;
	ata->pass.spt = 255;
	ata->pass.bpt = ata->pass.bps * ata->pass.spt;
	ata->pass.type = 1;
	ata->xirq = cb;
	ata->xptr = p;
	ata->xid = id;
	memset(ata->pass.serial,' ',20);
	memcpy(ata->pass.serial,"IDDQD",strlen("IDDQD"));
	memset(ata->pass.mcver,' ',8);
	memset(ata->pass.model,' ',40);
	memcpy(ata->pass.model,"Xpeccy HDD image",strlen("Xpeccy HDD image"));
	ata->image = NULL;
	ata->file = NULL;
	ata->reg.state = 0;
	return ata;
}

void ataDestroy(ATADev* ata) {
	free(ata);
}

void ataReset(ATADev* ata) {
	ata->reg.state = HDF_DRDY | HDF_DSC;
	ata->reg.err = 0x01;		// err contains 01 after reset (it means no errors detected)
	ata->reg.count = 0x01;
	ata->reg.sec = 0x01;
	ata->reg.cyl = 0x0000;
	ata->reg.head = 0x00;
	ata->buf.mode = HDB_IDLE;
	ata->buf.pos = 0;
	ata->idle = 0;
	ata->sleep = 0;
	ata->standby = 0;
}

void ataClearBuf(ATADev* dev) {
	memset(dev->buf.data, 0x00, HDD_BUFSIZE);
}

void ataSetSector(ATADev* dev, int nr) {
	dev->lba = nr;
	if (dev->hasLBA && (dev->reg.head & HDF_LBA)) {
		dev->reg.sec = nr & 0xff;
		dev->reg.cyl = (nr >> 8) & 0xffff;
		dev->reg.head &= 0xf0;
		dev->reg.head |= ((nr >> 24) & 0x0f);
	} else {
		if (nr < dev->maxlba) {
			dev->reg.cyl = nr / (dev->pass.hds * dev->pass.spt);
			int tmp = nr % (dev->pass.hds * dev->pass.spt);
			dev->reg.head = tmp / dev->pass.spt;
			dev->reg.sec = tmp % dev->pass.spt + 1;
		}
	}
}

void ataNextSector(ATADev* dev) {
	if (dev->lba < (dev->maxlba - 1)) {
		dev->lba++;
	}
	ataSetSector(dev,dev->lba);
}

void ataSetLBA(ATADev* dev) {
	if (dev->hasLBA && (dev->reg.head & HDF_LBA)) {
		dev->lba = dev->reg.sec | (dev->reg.cyl << 8) | ((dev->reg.head & 0x0f) << 24);		// LBA28
	} else {
		dev->lba = ((dev->reg.cyl * dev->pass.hds + (dev->reg.head & 0x0f)) * dev->pass.spt) + dev->reg.sec - 1;
	}
}

void ata_rd_sector(FILE* file, int nr, int sz, int off, char* buf) {
	if (file) {
		fseek(file, nr * sz + off, SEEK_SET);
		fread(buf, sz, 1, file);
	} else {
		memset(buf, 0x00, sz);
	}
}

void ataReadSector(ATADev* dev) {
//	long nps;
	ataSetLBA(dev);
	if (dev->lba >= dev->maxlba) {					// sector not found
		dev->reg.state |= HDF_ERR;
		dev->reg.err |= (HDF_ABRT | HDF_IDNF);
	} else {
		ata_rd_sector(dev->file, dev->lba, dev->pass.bps, dev->offset, (char*)dev->buf.data);
	}
}

void ata_wr_sector(FILE* file, int nr, int sz, int off, char* buf) {
	if (file) {
		fseek(file, nr * sz + off, SEEK_SET);
		fwrite(buf, sz, 1, file);
	}
}

void ataWriteSector(ATADev* dev) {
	ataSetLBA(dev);
	if (dev->lba >= dev->maxlba) {			// sector not found
		dev->reg.state |= HDF_ERR;
		dev->reg.err |= (HDF_ABRT | HDF_IDNF);
	} else {
		ata_wr_sector(dev->file, dev->lba, dev->pass.bps, dev->offset, (char*)dev->buf.data);
	}
}

void ataAbort(ATADev* dev) {
	dev->reg.state |= HDF_ERR;
	dev->reg.err |= HDF_ABRT;
}

void ataExec(ATADev* dev, unsigned char cm) {
	dev->reg.state = HDF_DRDY | HDF_DSC;
	dev->reg.err = 0x00;
	switch (dev->type) {
	case IDE_ATA:
	// printf("ATA exec %.2X (CHS=%X:%X:%X, count=%X)\n",cm,dev->reg.cyl,dev->reg.head & 0x0f, dev->reg.sec, dev->reg.count);
		dev->dma = 0;
		switch (cm) {
			case 0x00:			// NOP
				break;
			case 0x08:			// device reset
				break;
			case 0x20:			// read sectors (w/retry)
			case 0x21:			// read sectors (w/o retry)
				ataReadSector(dev);
				dev->buf.pos = 0;
				dev->buf.mode = HDB_READ;
				dev->reg.state |= HDF_DRQ;
				if (dev->inten)
					dev->xirq(dev->xid, dev->xptr);
					//dev->intrq = 1;		// non-dma transfer: INT on each sector in buffer
				break;
			case 0x22:			// read long (w/retry) TODO: read sector & ECC
			case 0x23:			// read long (w/o retry)
				ataAbort(dev);
				break;
			case 0x30:			// write sectors (w/retry)
			case 0x31:			// write sectors (w/o retry)
			case 0x3c:			// write verify
				dev->buf.pos = 0;
				dev->buf.mode = HDB_WRITE;
				dev->reg.state |= HDF_DRQ;
				break;
			case 0x32:			// write long (w/retry)
			case 0x33:			// write long (w/o retry)
				ataAbort(dev);
				break;
			case 0x40:			// verify sectors (w/retry)	TODO: is it just read sectors until error or count==0 w/o send buffer to host?
			case 0x41:			// verify sectors (w/o retry)
				do {
					ataReadSector(dev);
					dev->reg.count--;
					if (dev->reg.count)
						ataNextSector(dev);
				} while (dev->reg.count != 0);
				if (dev->inten)
					dev->xirq(dev->xid, dev->xptr);
					//dev->intrq = 1;		// generate int after all sectors verified
				break;
			case 0x50:			// format track; TODO: cyl = track; count = spt; drq=1; wait for buffer write, ignore(?) buffer; format track;
				break;
			case 0x90:			// execute drive diagnostic; FIXME: both drives must do this
				dev->reg.err = 0x01;
				break;
			case 0x91:			// initialize drive parameters; pass.spt = reg.count; pass.heads = (reg.head & 15) + 1;
				dev->pass.spt = dev->reg.count;
				dev->pass.hds = (dev->reg.head & 0x0f) + 1;
				break;
			case 0x94:			// standby immediate; TODO: if reg.count!=0 in idle/standby commands, HDD power off
			case 0xe0:
				dev->standby = 1;
				break;
			case 0x95:			// idle immediate
			case 0xe1:
				dev->idle = 1;
				break;
			case 0x96:			// standby
			case 0xe2:
				dev->standby = 1;
				break;
			case 0x97:			// idle
			case 0xe3:
				dev->idle = 1;
				break;
			case 0x98:			// check power mode
			case 0xe5:			// if drive is in, set sector count register to 0x00, if idle - to 0xff
				dev->reg.count = dev->idle ? 0xff : 0x00;
				break;
			case 0x99:			// sleep
			case 0xe6:
				dev->sleep = 1;
				break;
			case 0x9a:			// vendor unique
			case 0xc0:
			case 0xc1:
			case 0xc2:
			case 0xc3:
				ataAbort(dev);
				break;
			case 0xc4:			// read multiple; NOTE: doesn't support for 1-sector buffer
				ataAbort(dev);
				break;
			case 0xc5:			// write multiple; NOTE: doesn't support for 1-sector buffer
				ataAbort(dev);
				break;
			case 0xc6:			// set multiple mode; NOTE: only 1-sector reading supported
				ataAbort(dev);
				break;
			case 0xc8:			// read DMA (w/retry)
			case 0xc9:			// read DMA (w/o retry)
				ataReadSector(dev);		// put sector in buffer
				dev->buf.pos = 0;
				dev->buf.mode = HDB_READ;
				dev->reg.state |= HDF_DRQ;
				dev->dma = 1;
				// ataAbort(dev);
				break;
			case 0xca:			// write DMA (w/retry)
			case 0xcb:			// write DMA (w/o retry)
				dev->buf.pos = 0;
				dev->buf.mode = HDB_WRITE;
				dev->reg.state |= HDF_DRQ;
				dev->dma = 1;
				// ataAbort(dev);
				break;
			case 0xdb:			// acknowledge media chge
				dev->reg.state |= HDF_ERR;	// NOTE: HDD isn't removable, return abort error
				dev->reg.err |= HDF_ABRT;
				break;
			case 0xdc:			// boot - post-boot; TODO: do nothing?
				break;
			case 0xdd:			// boot - pre-boot; TODO: do nothing?
				break;
			case 0xde:			// door lock
				break;
			case 0xdf:			// door unlock
				break;
			case 0xe4:			// read buffer
				dev->buf.pos = 0;
				dev->buf.mode = HDB_READ;
				dev->reg.state |= HDF_DRQ;
				break;
			case 0xe8:
				dev->buf.pos = 0;	// write buffer
				dev->buf.mode = HDB_WRITE;
				dev->reg.state |= HDF_DRQ;
				break;
			case 0xe9:			// write same
				ataAbort(dev);
				break;
			case 0xec:			// identify drive
				ataClearBuf(dev);
				dev->buf.data[0] = 0x04;
				dev->buf.data[1] = 0x00;							// main word
				dev->buf.data[2] = dev->pass.cyls & 0xff;
				dev->buf.data[3] = ((dev->pass.cyls & 0xff00) >> 8);		// cylinders
				dev->buf.data[6] = dev->pass.hds & 0xff;
				dev->buf.data[7] = ((dev->pass.hds & 0xff00) >> 8);		// heads
				dev->buf.data[8] = dev->pass.bpt & 0xff;
				dev->buf.data[9] = ((dev->pass.bpt & 0xff00) >> 8);		// bytes per track
				dev->buf.data[10] = dev->pass.bps & 0xff;
				dev->buf.data[11] = ((dev->pass.bps & 0xff00) >> 8);		// bytes per sector
				dev->buf.data[12] = dev->pass.spt & 0xff;
				dev->buf.data[13] = ((dev->pass.spt & 0xff00) >> 8);		// sector per track
				copyStringToBuffer(&dev->buf.data[20],dev->pass.serial,20);	// serial (20 bytes)
				dev->buf.data[40] = dev->pass.type & 0xff;
				dev->buf.data[41] = ((dev->pass.type & 0xff00) >> 8);		// buffer type
				dev->buf.data[42] = dev->pass.vol & 0xff;
				dev->buf.data[43] = ((dev->pass.vol & 0xff00) >> 8);		// buffer size
				copyStringToBuffer(&dev->buf.data[46],dev->pass.mcver,8);	// microcode version (8 bytes)
				copyStringToBuffer(&dev->buf.data[54],dev->pass.model,10);	// model (40 bytes)
				dev->buf.data[99] = (dev->hasDMA ? 0x01 : 0x00) | (dev->hasLBA ? 0x02 : 0x00);	// lba/dma support
				dev->buf.pos = 0;
				dev->buf.mode = HDB_READ;
				dev->reg.state |= HDF_DRQ;
				//printf("request hdd info\n");
				break;
			case 0xef:			// set features
				break;
			default:
				switch (cm & 0xf0) {
					case 0x10:			// 0x1x: recalibrate
						dev->reg.cyl = 0x0000;
						break;
					case 0x70:			// seek; TODO: if cylinder/head is out of range - must be an error?
						break;
					case 0x80:			// vendor unique
					case 0xf0:
						ataAbort(dev);
						break;
					default:
						ataAbort(dev);
						printf("HDD exec: command %.2X isn't emulated\n",cm);
						break;
				}
				break;
		}
		break;
	}
}

unsigned short ataRd(ATADev* dev,int prt) {
	unsigned short res = 0xffff;
	if ((dev->type != IDE_ATA) || (dev->image == NULL)/* || dev->sleep*/) return res;
	switch (prt) {
		case HDD_DATA:
			if ((dev->buf.mode == HDB_READ) && (dev->reg.state & HDF_DRQ)) {
				res = dev->buf.data[dev->buf.pos] | (dev->buf.data[dev->buf.pos + 1] << 8);	// low-hi
				dev->buf.pos += 2;
				if (dev->buf.pos >= HDD_BUFSIZE) {
					dev->buf.pos = 0;
					if ((dev->reg.com & 0xf0) == 0x20) {
						dev->reg.count--;
						if (dev->reg.count == 0) {
							dev->buf.mode = HDB_IDLE;
							dev->reg.state &= ~HDF_DRQ;
						} else {
							ataNextSector(dev);
							ataReadSector(dev);
							if (!dev->dma && dev->inten)
								dev->xirq(dev->xid, dev->xptr);
								//dev->intrq = 1;
						}
					} else {
						dev->buf.mode = HDB_IDLE;
						dev->reg.state &= ~HDF_DRQ;
					}
				}
			}
			break;
		case HDD_COUNT:
			res = dev->reg.count;
			break;
		case HDD_SECTOR:
			res = dev->reg.sec;
			break;
		case HDD_CYL_LOW:
			res = dev->reg.cyl & 0xff;
			break;
		case HDD_CYL_HI:
			res = ((dev->reg.cyl & 0xff00) >> 8);
			break;
		case HDD_HEAD:
			res = dev->reg.head;
			break;
		case HDD_ERROR:
			res = dev->reg.err;
			break;
		case HDD_STATE:
			res = dev->reg.state;
			dev->intrq = 0;		// host reading the status register = INT cleared
			break;
		case HDD_ASTATE:
			res = dev->reg.state;
			// this register doesn't reset interrupt line
			break;
		default:
			printf("HDD in: port %.3X isn't emulated\n",prt);
//			throw(0);
	}
	return res;
}

void ataWr(ATADev* dev, int prt, unsigned short val) {
	if ((dev->type != IDE_ATA) || (dev->image == NULL)/* || dev->sleep*/) return;
	switch (prt) {
		case HDD_DATA:
			if ((dev->buf.mode == HDB_WRITE) && (dev->reg.state & HDF_DRQ)) {
				dev->buf.data[dev->buf.pos++] = (val & 0xff);			// low
				dev->buf.data[dev->buf.pos++] = ((val & 0xff00) >> 8);		// hi
				if (dev->buf.pos >= HDD_BUFSIZE) {
					dev->buf.pos = 0;
					if ((dev->reg.com & 0xf0) == 0x30) {
						ataWriteSector(dev);
						if (!dev->dma && dev->inten)			// sector is writed, INT
							dev->xirq(dev->xid, dev->xptr);
							//dev->intrq = 1;
						dev->reg.count--;
						if (dev->reg.count == 0) {
							dev->buf.mode = HDB_IDLE;
							dev->reg.state &= ~HDF_DRQ;
						} else {
							ataNextSector(dev);
						}
					} else {
						dev->buf.mode = HDB_IDLE;
						dev->reg.state &= ~HDF_DRQ;
					}
				}
			}
			break;
		case HDD_COUNT:
			dev->reg.count = val & 0xff;
			break;
		case HDD_SECTOR:
			dev->reg.sec = val & 0xff;
			break;
		case HDD_CYL_LOW:
			dev->reg.cyl &= 0xff00;
			dev->reg.cyl |= (val & 0xff);
			break;
		case HDD_CYL_HI:
			dev->reg.cyl &= 0x00ff;
			dev->reg.cyl |= ((val & 0xff) << 8);
			break;
		case HDD_HEAD:
			dev->reg.head = val & 0xff;
			break;
		case HDD_COM:
			dev->reg.com = val & 0xff;
			ataExec(dev,dev->reg.com);
			if (dev->inten)
				dev->xirq(dev->xid, dev->xptr);
				//dev->intrq = 1;		// host writing the command register = INT
			break;
		case HDD_CTRL:
			dev->inten = (val & 2) ? 0 : 1;
			if (val & 0x04) {
				ataReset(dev);
				if (dev->inten)
					dev->xirq(dev->xid, dev->xptr);
					//dev->intrq = 1;	// INT on soft reset
			}
			break;
		case HDD_FEAT:
			break;
		default:
			printf("HDD out: port %.3X isn't emulated\n",prt);
//			throw(0);
	}
}

// IDE interface

void ide_irq(int t, void* p) {
	IDE* ide = p;
	ide->xirq(t, ide->xptr);
}

IDE* ideCreate(int tp, cbirq cb, void* p) {
	IDE* ide = (IDE*)malloc(sizeof(IDE));
	if (ide) {
		memset(ide, 0, sizeof(IDE));
		ide->xirq = cb;
		ide->xptr = p;
		ide->master = ataCreate(IDE_NONE, ide_irq, ide, IRQ_HDD_PRI);
		ide->slave = ataCreate(IDE_NONE, ide_irq, ide, IRQ_HDD_PRI);
		ide->curDev = ide->master;
		ide->smuc.fdd = 0xc0;
		ide->smuc.sys = 0x00;
		ide->smuc.nv = nvCreate();
		//ide->type = tp;
		ide_set_type(ide, tp);
	}
	return ide;
}

void ideDestroy(IDE* ide) {
	ideCloseFiles(ide);
	ataDestroy(ide->master);
	ataDestroy(ide->slave);
	free(ide);
}

// TODO: check extension

void ata_load_raw(ATADev* dev) {
	fseek(dev->file, 0, SEEK_END);
	long fsz = ftell(dev->file);
	long rsz = 16*63*512;			// 1 cylinder size (16 heads, 63 sectors, 512 bytes/sec)
	dev->maxlba = (fsz / rsz) + ((fsz % rsz) ? rsz : 0);		// in 512byte units
	dev->pass.hds = 16;
	dev->pass.spt = 63;
	dev->pass.cyls = (dev->maxlba / 16 / 63);
	rewind(dev->file);
	dev->offset = 0;
}

void ata_load_hdi(ATADev* dev) {
	fseek(dev->file, 8, SEEK_SET);
	dev->offset = fgeti(dev->file);		// header size = data offset
	fgeti(dev->file);			// data size
	dev->pass.bps = fgeti(dev->file);	// sector size
	printf("hdi bps = %i\n", dev->pass.bps);
	dev->pass.spt = fgeti(dev->file);	// sectors/track
	dev->pass.hds = fgeti(dev->file);	// heads
	dev->pass.cyls = fgeti(dev->file);	// cylinders
	dev->maxlba = dev->pass.spt * dev->pass.hds * dev->pass.cyls;
	fseek(dev->file, dev->offset, SEEK_SET);
}

typedef struct {
	const char* ext;
	void(*load)(ATADev*);
} HDDImageDsc;

HDDImageDsc hdd_file_tab[] = {
	{"hdi", ata_load_hdi},
	{NULL, ata_load_raw}
};

void ideSetImage(IDE *ide, int wut, const char *name) {
	ATADev* dev = NULL;
	if (wut == IDE_MASTER)
		dev = ide->master;
	else if (wut == IDE_SLAVE)
		dev = ide->slave;
	if (dev == NULL) return;
	if (dev->file) fclose(dev->file);
	if (strlen(name) == 0) {
		free(dev->image);
		dev->image = NULL;
		dev->file = NULL;
	} else {
		dev->image = realloc(dev->image,strlen(name) + 1);
		strcpy(dev->image,name);
		dev->file = fopen(dev->image,"rb+");
		if (dev->file) {
			const char* ptr = strrchr(dev->image, '.');
			if (ptr) {
				ptr++;
				HDDImageDsc* itm = hdd_file_tab;
				while((itm->ext != NULL) && strcmp(itm->ext, ptr))
					itm++;
				itm->load(dev);
			} else {
				ata_load_raw(dev);
			}
		} else {
			free(dev->image);
			dev->image = NULL;
		}
	}
}

ATAPassport ideGetPassport(IDE* ide, int iface) {
	ATAPassport res;
	switch(iface) {
		case IDE_MASTER:
			res = ide->master->pass;
			break;
		case IDE_SLAVE:
			res = ide->slave->pass;
			break;
	}
	return res;
}

// FAT 16/32 operations

int get_partition_type(ATADev* dev, int sn) {
	int r = FS_UNKNOWN;
	char buf[512];
	ata_rd_sector(dev->file, sn, dev->pass.bps, dev->offset, buf);
	if (!strncmp(buf + 0x52, "FAT16", 5)) {
		r = FS_FAT16;
	} else if (strncmp(buf + 0x52, "FAT32", 5)) {
		r = FS_FAT32;
	} else if ((buf[0x1fe] == 0x55) && (buf[0x1ff] == 0xaa)) {	// ???. MBR may be at sector 0 and at begin of extend partition
		r = FS_MBR;
	}
	return r;
}

int buf_get_wrd(char* buf, int n) {
	return (buf[n] & 0xff) | ((buf[n+1] & 0xff) << 8);
}

int buf_get_int(char* buf, int n) {
	return (buf[n] & 0xff) | ((buf[n+1] & 0xff) << 8) | ((buf[n+2] & 0xff) << 16) | ((buf[n+3] & 0xff) << 24);
}

// sn - fat partition start sector
fatParam get_fat_params(ATADev* dev, int sn) {
	char buf[512];
	fatParam p;
	p.fatType = get_partition_type(dev, sn);
	if ((p.fatType == FS_FAT16) || (p.fatType == FS_FAT32)) {
		ata_rd_sector(dev->file, sn, 512, dev->offset, buf);
		p.prtStart = sn;
		p.clstSize = buf[0x0d] & 0xff;
		p.fatStart = buf_get_wrd(buf, 0x0e);
		p.fatCopies = buf[0x10] & 0xff;
		p.fatSize = buf_get_int(buf, 0x24);
		p.dataStart = p.fatStart + p.fatCopies * p.fatSize;
		p.rootClst = buf_get_int(buf, 0x2c);
	} else {
		p.fatType = FS_UNKNOWN;
	}
	return p;
}

// return 1.. as 1st free cluster
// return 0 if not found
int get_free_cluster(ATADev* dev, fatParam* p) {
	int pos = dev->offset + dev->pass.bps * (p->prtStart + p->fatStart);
	int cnt = p->fatSize;
	int r = 0;
	int i = 0;
	int n;
	int(*foo)(FILE*);
	switch(p->fatType) {
		case FS_FAT16:
			cnt <<= 8;		// 256 entries/sector, 2byte entries
			foo = &fgetw;
			break;
		case FS_FAT32:
			cnt <<= 7;		// 128 entries/sector, 4byte entries
			foo = &fgeti;
			break;
		default: cnt = 0;
	}
	fseek(dev->file, pos, SEEK_SET);	// to start of fat (TODO: entry 0 must be skipped, but its not 0 anyway)
	while (!r && (cnt > 0)) {
		n = foo(dev->file);
		if (n == 0) {
			r = i;
		}
		i++;
		cnt--;
	}
	return r;
}

// -1 -> end of chain
// 0 -> error
int get_next_cluster(ATADev* dev, fatParam* p, int n) {
	int r = 0;
	int pos = (p->prtStart + p->fatStart) * dev->pass.bps + dev->offset;
	switch(p->fatType) {
		case FS_FAT16:
			fseek(dev->file, pos + n * 2, SEEK_SET);
			r = fgetw(dev->file);
			if (r > 0x0ff7) r = -1;
			break;
		case FS_FAT32:
			fseek(dev->file, pos + n * 4, SEEK_SET);
			r = fgeti(dev->file);
			if (r > 0x0ffffff7) r = -1;
			break;
	}
	return r;
}

void set_cluster(ATADev* dev, fatParam* p, int n, int v) {
	int pos = (p->prtStart + p->fatStart) * dev->pass.bps + dev->offset;
	switch(p->fatType) {
		case FS_FAT16:
			fseek(dev->file, pos + n * 2, SEEK_SET);
			if (v < 0) v = 0x0ff8;
			for (pos = 0; pos < p->fatCopies; p++) {
				fputw(v, dev->file);
				fseek(dev->file, p->fatSize * dev->pass.bps - 2, SEEK_CUR);
			}
			break;
		case FS_FAT32:
			fseek(dev->file, pos + n * 4, SEEK_SET);
			if (v < 0) v = 0x0ffffff8;
			for (pos = 0; pos < p->fatCopies; p++) {
				fputi(v, dev->file);
				fseek(dev->file, p->fatSize * dev->pass.bps - 4, SEEK_CUR);
			}
			break;
	}
}

// cn - any cluster inside chain, end of chain will be found automaticly.
// return 0 if no space
// return new cluster nr on success
int extend_chain(ATADev* dev, fatParam* p, int cn) {
	int ln = cn;
	// ln = last cluster of chain
	do {
		cn = get_next_cluster(dev, p, ln);
		if (cn > 0) ln = cn;
	} while (cn > 0);
	// nn = free cluster nr
	int nn = get_free_cluster(dev, p);
	if (nn < 1) return 0;
	// update fat(s)
	set_cluster(dev, p, ln, nn);
	set_cluster(dev, p, nn, -1);	// -1 means 'end of chain' mark
	return nn;
}

void read_cluster(ATADev* dev, fatParam* p, int n, int max, char* buf) {
	int sn = p->prtStart + p->dataStart + p->clstSize * n;
	if (max < p->clstSize * dev->pass.bps) {
		max = p->clstSize * dev->pass.bps;
	}
	ata_rd_sector(dev->file, sn, max, dev->offset, buf);
}

/*
int create_file(ATADev* dev, fatParam* p, int dir, const char* name, const char* ext, int size, char* buf) {
	return 0;
}
*/

// IDE controller

// dummy

int ide_dum_rd(IDE* ide, int port, int* val, int dos) {return 0;}
int ide_dum_wr(IDE* ide, int port, int val, int dos) {return 0;}

int ide_ata_rd(IDE* ide, int adr, int hi) {
	int res;
	if (hi) {
		res = (ide->bus >> 8) & 0xff;
	} else {
		ide->bus = ataRd(ide->curDev, adr);
		res = ide->bus & 0xff;
	}
	return res;
}

void ide_ata_wr(IDE* ide, int adr, int hi, int val) {
	if (hi) {
		ide->bus &= 0xff;
		ide->bus |= (val << 8);
	} else {
		ide->bus &= 0xff00;
		ide->bus |= (val & 0xff);
		ataWr(ide->curDev, adr, ide->bus);
	}
}

// common

int ide_common_rd(IDE* ide, ataAddr adr) {
	return ide_ata_rd(ide, adr.port, adr.high);
}

void ide_common_wr(IDE* ide, ataAddr adr, int val) {
	ide_ata_wr(ide, adr.port, adr.high, val);
}

// atm2

ataAddr ide_atm_decode(int port, int dosen, int wr) {
	ataAddr res;
	res.iorq = (((port & 0x001f) == 0x000f) && dosen) ? 1 : 0;
	res.hdd = 1;
	res.high = ((port & 0x1ff) == 0x10f) ? 1 : 0;
	res.port = (port & 0xe0) >> 5;
	return res;
}

// nemo evo

ataAddr ide_nemoevo_decode(int port, int dosen, int wr) {
	ataAddr res;
	res.iorq = (((port & 0xff) == 0xc8) || ((port & 0xff) == 0x11) || ((port & 0x1f) == 0x10)) ? 1 : 0;
	res.hdd = 1;
	res.high = ((port & 0xff) == 0x11) ? 1 : 0;
	res.port = (port & 0xe0) >> 5;
	return res;
}

int ide_nemoevo_rd(IDE* ide, ataAddr adr) {
	if (adr.port == HDD_DATA) {
		if (adr.high) {
			ide->hiTrig = 0;				// 11 : high, next 10 is low
		} else {
			if (ide->hiTrig) adr.high = 1;			// 10 : high byte
			ide->hiTrig ^= 1;				// switch trigger
		}
	} else {
		ide->hiTrig = 0;		// non-data ports : next 10 is low
	}
	return ide_ata_rd(ide, adr.port, adr.high);
}

void ide_nemoevo_wr(IDE* ide, ataAddr adr, int val) {
	if (adr.hdd) {
		if (adr.port == HDD_DATA) {
			if (adr.high) {
				ide->bus &= 0x00ff;
				ide->bus |= (val << 8);
				ide->hiTrig = 2;		// 11 : high, next 10 is low+wr
			} else {
				if (ide->hiTrig == 0) {		// 10 : low
					ide->bus &= 0xff00;
					ide->bus |= (val & 0xff);
					ide->hiTrig = 1;
				} else if (ide->hiTrig == 1) {	// 10 : high + wr
					ide->bus &= 0x00ff;
					ide->bus |= ((val & 0xff) << 8);
					ataWr(ide->curDev, 0, ide->bus);
					ide->hiTrig = 0;
				} else if (ide->hiTrig == 2) {	// 10 : low + wr (after 11)
					ide->bus &= 0xff00;
					ide->bus |= val;
					ataWr(ide->curDev, 0, ide->bus);
					ide->hiTrig = 0;
				}
			}
		} else {
			ide->hiTrig = 0;		// non-data ports : next 10 is low
			ataWr(ide->curDev, adr.port, val);
		}
	}
}

// nemo

ataAddr ide_nemo_decode(int port, int dosen, int wr) {
	ataAddr res;
	res.iorq = (dosen || (port & 6)) ? 0 : 1;
	res.hdd = 1;
	res.high = ((port & 0xe1) == 0x01) ? 1 : 0;
	res.port = (port & 0xe0) >> 5;
	return res;
}

// nemo a8

ataAddr ide_nemoa8_decode(int port, int dosen, int wr) {
	ataAddr res;
	res.iorq = (dosen || (port & 6)) ? 0 : 1;
	res.hdd = 1;
	res.high = ((port & 0x1e0) == 0x100) ? 1 : 0;
	res.port = (port & 0xe0) >> 5;
	return res;
}

// smuc
// SMUC: dos, a0=0,a1=a5=a7=a11=a12=1	xxx1 1xxx 1x1x xx10

ataAddr ide_smuc_decode(int port, int dosen, int wr) {
	ataAddr res;
	res.iorq = (((port & 0x18a3) == 0x18a2) && dosen) ? 1 : 0;
	res.hdd = ((port & 0xf8ff) == 0xf8be) ? 1 : 0;
	if (port == 0xd8be) {
		res.hdd = 1;
		res.high = 1;
	} else {
		res.high = 0;
	}
	res.port = (port & 0x700) >> 8;
	return res;
}

int ide_smuc_rd(IDE* ide, ataAddr adr) {
	int res = 0xff;
	if (adr.hdd) {
		res = ide_ata_rd(ide, adr.port, adr.high);
	} else {
		switch (adr.port) {
			case 0x5fba:		// version
				res = 0x28;	// 1
				break;
			case 0x5fbe:		// revision
				res = 0x40;	// 2
				break;
			case 0xffba:		// system
				res = (nvRd(ide->smuc.nv) ? 0xff : 0xbf);	// TODO: b7: INTRQ from HDD/CF, b6:SDA?
				break;
			case 0x7fba:		// virtual fdd
				res = ide->smuc.fdd | 0x3f;
				break;
			case 0x7ebe:		// pic (not used)
			case 0x7fbe:
				res = 0xff;
				break;
			case 0xdfba:		// cmos
				res = (ide->smuc.sys & 0x80) ? 0xff : cmos_rd(ide->smuc.cmos, CMOS_DATA); // ide->smuc.cmos->data[ide->smuc.cmos->adr];
				break;
		}
	}
	return res;
}

void ide_smuc_wr(IDE* ide, ataAddr adr, int val) {
	if (adr.hdd) {
		ide_ata_wr(ide, adr.port, adr.high, val);
	} else {
		switch (adr.port) {
			case 0xffba:			// system
				ide->smuc.sys = val;
				nvWr(ide->smuc.nv, val & 0x10, val & 0x40, val & 0x20);		// nv,sda,scl,wp
				break;
			case 0x7fba:			// virtual fdd
				ide->smuc.fdd = val & 0xc0;
				break;
			case 0xdfba:			// cmos
				if (ide->smuc.sys & 0x80) {		// data
					cmos_wr(ide->smuc.cmos, CMOS_DATA, val);
				} else {				// address
					cmos_wr(ide->smuc.cmos, CMOS_ADR, val);
				}
				break;
		}
	}
}

// profi

ataAddr ide_profi_decode(int port, int dosen, int wr) {
	ataAddr res;
	if (wr) port ^= 0x20;	// wr: eb -> cb; wr 0eb<->0cb; now rd/wr 0EB is data high
	res.iorq = (((port & 0x00ff) == 0x00cb) || ((port & 0x7ff) == 0xeb)) ? 1 : 0;
	if (port == 0x06ab) {
		res.hdd = 0;
		res.iorq = 1;
	} else {
		res.hdd = 1;
	}
	res.port = (port & 0x700) >> 8;
	res.high = ((port & 0x7ff) == 0xeb) ? 1 : 0;
	return res;
}

// smk

ataAddr ide_smk_decode(int port, int dosen, int wr) {
	ataAddr res;
	res.iorq = ((port & 0xfff0) == 0xffe0) ? 1 : 0;
	res.hdd = 1;
	res.port = ((port >> 1) & 7) ^ 7;
	res.high = 0;
	if (port & 1) res.port |= 0x10;	// 0x16, 0x17
	if (res.port == 0x10) {
		res.high = 1;
		res.port = HDD_DATA;
	}
	return res;
}

void ide_smk_wr(IDE* ide, ataAddr adr, int val) {
	if (adr.hdd) {
		if (adr.port == HDD_DATA) {
			if (adr.high) {
				ide->bus &= 0x00ff;
				ide->bus |= ((val << 8) & 0xff);
				ataWr(ide->curDev, adr.port, ide->bus);
			} else {
				ide->bus &= 0xff00;
				ide->bus |= (val & 0xff);
			}
		} else {
			ide->bus &= 0xff00;
			ide->bus |= (val & 0xff);
			ataWr(ide->curDev, adr.port, ide->bus);
		}
	}
}

// upd7261 (nec pc98xx)
// a0 = 0: rd/wr controller data
// a0 = 1: rd status/wr command

enum {
	SASI_IDLE = 0,		// drq=1, bsy=0, cxd=0, ixo=0, msg=0 wr80h is target, exit by sel 0->1 to cbd
	SASI_COM,		// drq=1, bsy=1, cxd=1, ixo=0, msg=0 wr80h is cdb command, calc cdb len, go to cbd
	SASI_CDB,		// drq=1, bsy=1, cxd=1, ixo=0, msg=0 wr80h is cdb, call exec after <cdb len> (excluding command)
	SASI_ARG,		// [OPTIONAL] drq=1, bsy=1, cxd=0, ixo=0, msg=0 wr80h is cdb arguments, exit after [count] bytes, go to exec
	SASI_RDAT,		// [OPTIONAL] execution, read data from device
	SASI_WDAT,		// [OPTIONAL] execution, write data to device
	SASI_RESP,		// [OPTIONAL] drq=1, bsy=1, cxd=1, ixo=1, msg=0 rd80h is command response, go to stat
	SASI_STAT,		// drq=1, bsy=1, cxd=1, ixo=1, msg=0 rd80h is status byte (0 succes, 1 error...), go to message
	SASI_MSG		// drq=1, bsy=1, cxd=1, ixo=1, msg=1 rd80h is message byte, go to idle
};

#define flgBSY	flag[0]		// 0:idle (wr 80h is target byte); 1:wr 80h is cdb/arg data
#define flgDRQ	flag[1]
#define flgCXD	flag[2]		// 0:waiting for additional data (example:10 bytes after C2 CDB), 1:waiting for CDB data
#define flgIXO	flag[3]
#define flgINT	flag[4]
#define flgMSG	flag[6]		// read msg from 80h (bsy=0 afer reading)

#define regRPOS reg[0]		// command response params
#define regRCNT	reg[1]
#define regCNT	reg[2]		// 0 is command, 1 to regPCNT = param number
#define regPCNT reg[3]		// waited params count for given command + 1
#define regSTAT	reg[4]
#define regMSG	reg[5]
#define regMODE	reg[6]
#define regERR	reg[7]
#define regOCR	reg[8]		// wr 82h
#define regSCNT	reg[9]
#define regCDB(_n) reg[16+((_n) & 15)]		// max CDB 12bytes

ataAddr ide_pc98_decode(int port, int dosen, int wr) {
	ataAddr res;
	res.iorq = ((port & 0x00fd) == 0x80);
	res.port = (port >> 1) & 1;
	res.hdd = 1;
	res.high = 0;
	return res;
}

void sasi_resp(IDE* ide, int n) {
	ide->regRCNT = n;
	ide->regRPOS = 0;
	ide->flgIXO = 1;
	ide->flgCXD = !n;
	ide->regMODE = n ? SASI_RESP : SASI_STAT;
}

void sasi_int(IDE* ide) {
	ide->flgINT = 1;
	if (ide->regOCR & 1) {		// if int enabled
		ide->xirq(IRQ_SASI, ide->xptr);
	}
}

int sasi_get_lba(IDE* ide) {
	int lba = (ide->regCDB(1) << 16);
	lba |= (ide->regCDB(2) << 8);
	lba |= (ide->regCDB(3));
	lba &= 0x1fffff;
	return lba;
}

// 00: test unit ready
void sasi_com00(IDE* ide) {
	if (ide->curDev->file) {
		ide->regSTAT = 0x00;	// success
	} else {
		ide->regSTAT = 0x02;	// not ready
		ide->regERR = 0x04;
	}
	ide->regMSG = 0x00;
	sasi_resp(ide, 0);
	sasi_int(ide);
}

// 01: recalibrate (pos @ track 0)
void sasi_com01(IDE* ide) {
	ide->curDev->lba = 0;
	ide->regSTAT = 0x00;
	ide->regMSG = 0x00;
	sasi_resp(ide, 0);
	sasi_int(ide);
}

// 03: request sense (get erorr information)
// resp: +0 error class/error code
//	+1-3 LBA
void sasi_com03(IDE* ide) {
	ide->resp[0] = ide->regERR;	// 04:not ready, 10:id crc, 14:record not found, 21:illegal address
	ide->resp[1] = (ide->curDev->lba >> 16) & 0x1f;
	ide->resp[2] = (ide->curDev->lba >> 8) & 0xff;
	ide->resp[3] = ide->curDev->lba & 0xff;
	// stat&FC=A4
	sasi_resp(ide, 4);
	ide->regSTAT = 0x00;
	ide->regMSG = 0x00;
}

void sasi_dummy(IDE* ide) {
	ide->regSTAT = 0;
	ide->regMSG = 0;
	sasi_resp(ide, 0);
	sasi_int(ide);
}

// 04:format drive (dummy)
void sasi_com04(IDE* ide) {sasi_dummy(ide);}
// 06:format trk (dummy)
void sasi_com06(IDE* ide) {sasi_dummy(ide);}

// 08:read
// [1,2,3]=lba, [4]=block count (00=100), [5]=control
void sasi_com08(IDE* ide) {
	ATADev* dev;
	if (ide->regMODE == SASI_CDB) {
		int lba = sasi_get_lba(ide);
		dev = ide->curDev;
		dev->lba = lba;
		ata_rd_sector(dev->file, dev->lba, dev->pass.bps, dev->offset, (char*)dev->buf.data);
		dev->buf.pos = 0;
		ide->regSCNT = ide->regCDB(4);
		ide->flgIXO = 0;
		ide->flgCXD = 0;
		ide->regMODE = SASI_RDAT;
		if (ide->regOCR & 2) {			// dmae
			ide->xirq(IRQ_SASI_DMAR, ide->xptr);
		}
	} else if (ide->regMODE == SASI_RDAT) {		// called after sector reading, go to next lba (if blocks > 0)
		ide->regSCNT--;
		if (ide->regSCNT == 0) {		// end of transfer
			ide->regSTAT = 0;
			ide->regMSG = 0;
			sasi_resp(ide, 0);
			sasi_int(ide);
		} else {
			dev = ide->curDev;
			dev->lba++;
			ata_rd_sector(dev->file, dev->lba, dev->pass.bps, dev->offset, (char*)dev->buf.data);
			dev->buf.pos = 0;
		}
	}
}

// 0a: write
void sasi_com0A(IDE* ide) {
	ATADev* dev;
	if (ide->regMODE == SASI_CDB) {
		int lba = sasi_get_lba(ide);
		dev = ide->curDev;
		dev->lba = lba;
		dev->buf.pos = 0;
		ide->regSCNT = ide->regCDB(4);
		ide->flgIXO = 0;
		ide->regMODE = SASI_WDAT;
		if (ide->regOCR & 2) {			// dmae
			ide->xirq(IRQ_SASI_DMAW, ide->xptr);
		}
	} else if (ide->regMODE == SASI_WDAT) {		// called after sector filled
		dev = ide->curDev;
		ata_wr_sector(dev->file, dev->lba, dev->pass.bps, dev->offset, (char*)dev->buf.data);
		dev->buf.pos = 0;
		dev->lba++;
		ide->regSCNT--;
		if (ide->regSCNT == 0) {	// end of transfer
			ide->regSTAT = 0;
			ide->regMSG = 0;
			sasi_resp(ide, 0);
			sasi_int(ide);
		}
	}
}

// 0b: seek
void sasi_com0B(IDE* ide) {
	int lba = sasi_get_lba(ide);
	ide->curDev->lba = lba;
	if (lba > ide->curDev->maxlba) {
		ide->regSTAT = 0x02;
		ide->regERR = 0x21;
	} else {
		ide->regSTAT = 0x00;
	}
	ide->regMSG = 0x00;
	sasi_resp(ide, 0);
	sasi_int(ide);
}

// args: (regCDB(x+1))
// +0,1		?
// +2,3		hi,lo = heads count - 1
// +4,5		hi,lo = cylinders count - 1
// +6,7		lo,hi = reduced write cylinder (10 bits)
// +8		0 (sector size - 00:256, 01:512)
// +9		0
// example: 01 01 00 03 01 54 40 00 00 00
void sasi_comC2(IDE* ide) {
	if (ide->regMODE == SASI_CDB) {		// after cdb
		ide->flgCXD = 0;
		ide->regPCNT = 11;
		ide->regCNT = 1;
		ide->regMODE = SASI_ARG;
	} else {				// after args
		// TODO: set drive params
		ide->curDev->pass.bps = (ide->regCDB(9) & 1) ? 512 : 256;
		ide->regSTAT = 0;
		ide->regMSG = 0;
		sasi_resp(ide, 0);
	}
}

typedef struct {
	int com;
	int pcnt;
	void(*call)(IDE*);
} sasiComDsc;
sasiComDsc sasi_com_tab[] = {
	{0x00, 6, sasi_com00},		// 00 test unit ready (int)
	{0x01, 6, sasi_com01},		// 01 recalibrate (int)
	{0x03, 6, sasi_com03},		// 03 request sense (pio)
	{0x04, 6, sasi_com04},		// 04 format drive (int)
	{0x05, 6, NULL},		// 05 verify (dma)
	{0x06, 6, sasi_com06},		// 06 format track (int)
	{0x08, 6, sasi_com08},		// 08 read (dma)
	{0x0a, 6, sasi_com0A},		// 0a write (dma)
	{0x0b, 6, sasi_com0B},		// 0b seek (dma, int)
	{0xc2, 10, sasi_comC2},		// c2 set drive parameters, +10 bytes (pio)
	{0xc3, 10, NULL},		// c3 (int)
	{-1, -1, NULL}
};

sasiComDsc* sasi_find_com(int com) {
	sasiComDsc* itm = sasi_com_tab;
	while ((itm->com != com) && (itm->com != -1))
		itm++;
	return itm;
}

void sasi_exec(IDE* ide) {
	sasiComDsc* itm = sasi_find_com(ide->regCDB(0));
	if (itm->call) {
		itm->call(ide);
	} else {
		printf("sasi com %.2X not implemented\n", ide->regCDB(0));
		ide->xirq(IRQ_BRK, ide->xptr);	// debug: command not implemented yet
		ide->regSTAT = 1;
		ide->regMSG = 0;
		ide->regMODE = SASI_STAT;
	}
}

// 0:command
// 1:b5:slave, b0-4=LBA16-20
// 2:LBA8-15
// 3:LBA0-7
// 4:block nr
// 5:control

// cmd b5,6,7 = group
// group0 - 6 bytes CDB
// group1 - 10 bytes
// group2-4 - reserved
// group5 - 12 bytes
// group6,7 - vendor specific

// adr.port = 0/1 (data/command-status)

// behavior:
// reset, wr 80,01 - this is device selection
// SEL 0->1->0
// c2,00,00,00,00,00 - set parameters. before each send (stat&FC=A8, cxd=1), after each send (stat&40=0)
// then send 10 bytes of params. before each (stat&FC=A0, cxd=0), after each (stat&40=0)
// (params: 01 01 00 03 01 54 40 00 00 00)
// status: (stat&FC=AC). read from 80h, wait (stat&40=0)
// msg: wait (stat&FC=BC), read 80h, wait (stat&40=0)
// after msg wait (stat&FC=00) <- drq=0,ack=0,bsy=0,msg=0,cxd=0,ixo=0 during idle state
void ide_pc98_wr(IDE* ide, ataAddr adr, int val) {
	if (adr.port & 1) {		// OCR
		// b0:inte
		// b1:dmae
		// b3:rst (1->0)
		// b5:sel
		// b6:nrdsw
		// b7:chen (external only)
		int oldocr = ide->regOCR;
		ide->regOCR = val;
		ide->flgINT = 0;
		if ((oldocr & 8) && !(val & 8)) {	// reset 1->0
			ide->flgBSY = 0;
			ide->flgIXO = 0;
			ide->flgCXD = 1;
			ide->flgDRQ = 1;
			ide->regMODE = SASI_IDLE;
		} else if (!(oldocr & 0x20) && (val & 0x20)) {	// sel 0->1
			ide->flgDRQ = 1;
			ide->flgCXD = 1;
			ide->flgBSY = 1;		// bus is grabbed (this is not 'device busy' signal)
			ide->regMODE = SASI_COM;
		}
	} else {			// com/data
		switch (ide->regMODE) {
			case SASI_IDLE:		// target byte (?)
				// nothing changed, SASI_COM starts on OCR.SEL
				break;
			case SASI_COM:
				ide->regCDB(0) = val;
				ide->regCNT = 1;
				switch(val & 0xe0) {
					case 0x00: ide->regPCNT = 6; break;
					case 0x20: ide->regPCNT = 10; break;
					case 0xc0: ide->regPCNT = 6; break;
					default: ide->regSTAT = 6; break;
				}
				ide->regMODE = SASI_CDB;
				break;
			case SASI_CDB:
			case SASI_ARG:
				ide->regCDB(ide->regCNT) = val;
				ide->regCNT++;
				if (ide->regCNT >= ide->regPCNT) {
					if (ide->regMODE == SASI_CDB) {
						ide->curDev = (ide->regCDB(1) & 0x20) ? ide->slave : ide->master;	// LUT
						ide->flgCXD = 0;
						// printf("sasi exec %.2X (%i)\n", ide->regCDB(0), !!(ide->regCDB(1) & 0x20));
					}
					sasi_exec(ide);
				}
				break;
			case SASI_WDAT:
				ide->curDev->buf.data[ide->curDev->buf.pos] = val;
				ide->curDev->buf.pos++;
				if (ide->curDev->buf.pos >= ide->curDev->pass.bps) {
					sasi_exec(ide);
				}
				break;
		}
	}
}

int ide_pc98_rd(IDE* ide, ataAddr adr) {
	int res = -1;
	if (adr.port & 1) {		// ISR
		if (ide->regOCR & 0x40)	{	// NRDSW
			// b0:int
			// b2:ixo (0:in, 1:out)
			// b3:cxd (0:cmd, 1:data)
			// b4:msg
			// b5:bsy
			// b6:ack (external only)
			// b7:req (drq)
			res = (ide->flgDRQ << 7) | (ide->flgBSY << 5) | (ide->flgMSG << 4) | (ide->flgCXD << 3) | (ide->flgIXO << 2) | (ide->flgINT);
		} else {
			// 9801f bios tests bit6,7==00
			res = 0x00;	// CT=00, DTx=011
			// DT values: 000-5.2MB, 001-10.5, 010-15.7, 011-20.9, 100-20.8, 101-31.2, 110-41.6, 111-unused
		}
	} else {
		switch (ide->regMODE) {
			case SASI_RDAT:
				res = ide->curDev->buf.data[ide->curDev->buf.pos];
				ide->curDev->buf.pos++;
				if (ide->curDev->buf.pos >= ide->curDev->pass.bps) {
					sasi_exec(ide);
				}
				break;
			case SASI_RESP:
				res = ide->resp[ide->regRPOS];
				ide->regRPOS++;
				if (ide->regRPOS >= ide->regRCNT) {
					ide->flgCXD = 1;
					ide->regMODE = SASI_STAT;
				}
				break;
			case SASI_STAT:
				res = ide->regSTAT;
				ide->flgMSG = 1;
				ide->regMODE = SASI_MSG;
				break;
			case SASI_MSG:
				res = ide->regMSG;
				ide->flgMSG = 0;
				ide->flgBSY = 0;
				ide->flgCXD = 0;
				ide->flgIXO = 0;
				ide->flgDRQ = 0;
				ide->regMODE = SASI_IDLE;
				break;
			default:
				res = 0xff;
				break;
		}
	}
	return res;
}

// terminal count: dma stops transfer data
void ide_pc98_tc(IDE* ide) {
	ide->regSCNT = 1;
	sasi_exec(ide);
}

// others

ataAddr ideDecoder(IDE* ide, int port, int dosen, int wr) {
	ataAddr res;
	res.port = 0xff;
	res.iorq = 0;
	res.hdd = 0;
	res.high = 0;
	if (ide->core) {
		if (ide->core->decode) {
			res = ide->core->decode(port, dosen, wr);
			if (!res.hdd) res.port = port;
		}
	}
	return res;
}

int ideIn(IDE* ide, int port, int* val, int dosen) {
	ataAddr adr = ideDecoder(ide, port, dosen, 0);
	if (!adr.iorq) return 0;
	int res = 0xff;
	if (ide->core) {
		if (ide->core->read)
			res = ide->core->read(ide, adr);
	}
	*val = res;
	return 1;
}

int ideOut(IDE* ide, int port, int val,int dosen) {
	ataAddr adr = ideDecoder(ide,port,dosen,1);
	if (!adr.iorq) return 0;
	if (adr.hdd && (adr.port == HDD_HEAD))
		ide->curDev = (val & HDF_DRV) ? ide->slave : ide->master;	// write to head reg: select MASTER/SLAVE
	if (ide->core) {
		if (ide->core->write)
			ide->core->write(ide, adr, val);
	}
	return 1;
}

void ide_tc(IDE* ide) {
	if (!ide->core) return;
	if (!ide->core->tc) return;
	ide->core->tc(ide);
}

void ideReset(IDE* ide) {
	ataReset(ide->master);
	ataReset(ide->slave);
	ide->curDev = ide->master;
	ide->regOCR = 0;
	ide->flgCXD = 0;
	ide->flgIXO = 0;
	ide->flgDRQ = 1;
	ide->regMODE = SASI_IDLE;
}

IDECore ide_core_tab[] = {
	{IDE_NEMO,	ide_nemo_decode,	ide_common_rd,	ide_common_wr,	NULL},
	{IDE_NEMOA8,	ide_nemoa8_decode,	ide_common_rd,	ide_common_wr,	NULL},
	{IDE_SMUC,	ide_smuc_decode,	ide_smuc_rd,	ide_smuc_wr,	NULL},
	{IDE_ATM,	ide_atm_decode,		ide_common_rd,	ide_common_wr,	NULL},
	{IDE_NEMO_EVO,	ide_nemoevo_decode,	ide_nemoevo_rd,	ide_nemoevo_wr,	NULL},
	{IDE_PROFI,	ide_profi_decode,	ide_common_rd,	ide_common_wr,	NULL},
	{IDE_SMK,	ide_smk_decode,		ide_common_rd,	ide_smk_wr,	NULL},
	{IDE_SASI,	ide_pc98_decode,	ide_pc98_rd,	ide_pc98_wr,	ide_pc98_tc},
	{IDE_NONE,	NULL,			NULL,		NULL,		NULL}
};

IDECore* find_ide_core(int id) {
	IDECore* itm = ide_core_tab;
	while ((itm->id != id) && (itm->id != IDE_NONE))
		itm++;
	return itm;
}

void ide_set_type(IDE* ide, int id) {
	IDECore* core = find_ide_core(id);
	if (core) {
		ide->type = id;
		ide->core = core;
	} else {
		ide->type = IDE_NONE;
		ide->core = NULL;
	}
}

void ideOpenFiles(IDE* ide) {
	if (ide->master->image) ide->master->file = fopen(ide->master->image,"rb+");		// NULL when file doesn't exist
	if (ide->slave->image) ide->slave->file = fopen(ide->slave->image,"rb+");
}

void ideCloseFiles(IDE* ide) {
	if (ide->master->file) fclose(ide->master->file);
	ide->master->file = NULL;
	if (ide->slave->file) fclose(ide->slave->file);
	ide->slave->file = NULL;
}

void ideSetRomSize(IDE* ide, size_t sz) {
	if (sz < 1) {
		if (ide->rom) free(ide->rom);
		ide->rom = NULL;
		ide->romsz = 0;
	} else {
		ide->rom = realloc(ide->rom, sz);
		ide->romsz = sz;
	}
}

void ideLoadRom(IDE* ide, const char* path) {
	FILE* file = fopen(path, "rb");
	if (!file) {
		ideSetRomSize(ide, 0);
	} else {
		fseek(file, 0, SEEK_END);
		size_t sz = ftell(file);
		ideSetRomSize(ide, sz);
		fseek(file, 0, SEEK_SET);
		fread(ide->rom, sz, 1, file);
		fclose(file);
	}
}
