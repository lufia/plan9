#include "u.h"
#include "../port/lib.h"
#include "mem.h"
#include "dat.h"
#include "fns.h"
#include "io.h"

typedef struct Vconfig Vconfig;
typedef struct Vinput Vinput;

enum {
	TypInput = 18,

	/* status */
	Acknowledge	= 1,
	Driver		= 2,
	DriverOk	= 4,
	FeaturesOk	= 8,
	Failed		= 0x80,
};

struct Vconfig {                /* common configuration (cap type 1) */
	u32int	devfeatsel;
	u32int	devfeat;
	u32int	drvfeatsel;
	u32int	drvfeat;

	u16int	msixcfg;
	u16int	nqueues;

	u8int	status;
	u8int	cfggen;
	u16int	queuesel;

	u16int	queuesize;
	u16int	queuemsixvect;

	u16int	queueenable;
	u16int	queuenotifyoff;

	u64int	queuedesc;
	u64int	queueavail;
	u64int	queueused;
};

/* https://docs.oasis-open.org/virtio/virtio/v1.1/cs01/virtio-v1.1-cs01.html#x1-3390008 */
struct Vinput {
	u8int	sel;
	u8int	subsel;
	u8int	size;
	u8int	reserved[5];
	union {
		char str[128];
		u8int bitmap[128];
		/* absinfo, devids */
	};
};

static int
matchvirtiocfgcap(Pcidev *p, int cap, int off, int typ)
{
	int bar;

	if(cap != 9 || pcicfgr8(p, off+3) != typ)
		return 1;

	bar = pcicfgr8(p, off+4);
	if(bar < 0 || bar >= nelem(p->mem)
	|| p->mem[bar].size == 0
	|| (p->mem[bar].bar & 3) != 0)
		return 1;

        return 0;
}

static int
virtiocap(Pcidev *p, int typ)
{
	return pcienumcaps(p, matchvirtiocfgcap, typ);
}

static void*
virtiomapregs(Pcidev *p, int cap, int size)
{
	int bar, len;
	uvlong addr, base;

	if(cap < 0)
		return nil;
	bar = pcicfgr8(p, cap+4) % nelem(p->mem);
	addr = pcicfgr32(p, cap+8);
	len = pcicfgr32(p, cap+12);
	if(size <= 0)
		size = len;
	else if(len < size)
		return nil;
	if(addr+len > p->mem[bar].size)
		return nil;
	base = p->mem[bar].bar & ~0xFULL;
	if((p->mem[bar].bar & 6) == 4 && bar+1 < nelem(p->mem))
		base |= (uvlong)p->mem[bar+1].bar << 32;
	addr += base;
	return vmap(addr, size);
}

void
kbdvirtio10link(void)
{
	Vconfig *cfg;
	Vinput *icfg;
	Pcidev *p;
	int cap;

	p = nil;
	while(p = pcimatch(p, 0x1AF4, 0x1040+TypInput)){
		if(p->rid == 0)		/* legacy/transitional; we want modern */
			continue;
		print("kbdvirtio10: %T vid %#ux did %#ux rid %d irq %d\n",
			p->tbdf, p->vid, p->did, p->rid, p->intl);
		if((cap = virtiocap(p, 1)) < 0)
			continue;
		cfg = virtiomapregs(p, cap, sizeof(Vconfig));
		if(cfg == nil)
			continue;
		icfg = virtiomapregs(p, virtiocap(p, 4), 0);
		if(icfg == nil)
			continue;

		/* device name */
		icfg->sel = 1;
		icfg->subsel = 0;
		coherence();
		print("kbdvirtio10: name=%*s\n", icfg->size, icfg->str);

		/* TODO */

		cfg->status = 0;
		while(cfg->status != 0)
			delay(1);
		cfg->status = Acknowledge|Driver;
	}
}
