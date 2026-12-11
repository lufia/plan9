#include "u.h"
#include "../port/lib.h"
#include "mem.h"
#include "dat.h"
#include "fns.h"
#include "io.h"

typedef struct Vconfig Vconfig;

typedef struct Vring Vring;
typedef struct Vdesc Vdesc;
typedef struct Vused Vused;
typedef struct Vevent Vevent;
typedef struct Vqueue Vqueue;

typedef struct Port Port;
typedef struct Ctlr Ctlr;

enum {
	TypConsole	= 3,

	/* status */
	Acknowledge	= 1,
	Driver		= 2,
	DriverOk	= 4,
	FeaturesOk	= 8,
	Failed		= 0x80,

	/* vring used flags */
	Unonotify	= 1,

	/* descriptor flags */
	Dwrite		= 2,

	/* struct sizes */
	AbsinfoSize	= 20,
	VringSize	= 4,
	VdescSize	= 16,
	VusedSize	= 8,
	VeventSize	= 8,

	Fmulti	= 1<<1,

	Vrxq	= 0,
	Vpt0txq	= 1,
	Vctlrxq	= 2,
	Vctltxq	= 3,
	Vpt1rxq	= 4,
	Vpt1txq	= 5,

	/* event type */
	Edevready	= 0,
	Edevadd		= 1,
	Edevrm		= 2,
	Eportready	= 3,
	Econsoleport	= 4,
	Eresize		= 5,
	Eportopen	= 6,
	Eportname	= 7,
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

struct Vring {
	u16int	flags;
	u16int	idx;
};

struct Vdesc {
	u64int	addr;
	u32int	len;
	u16int	flags;
	u16int	next;
};

struct Vused {
	u32int	id;
	u32int	len;
};

struct Vevent {
	u32int	id;
	u16int	event;
	u16int	value;
};

struct Vqueue {
	Lock;

	uint	size;

	Vdesc	*desc;

	Vring	*avail;
	u16int	*availent;
	u16int	*availevent;

	Vring	*used;
	Vused	*usedent;
	u16int	*usedevent;
	u16int	lastused;

	void	*notify;
};

struct Port {
	u32int	id;
	char	*name;
	Vqueue	*rxq;
	Vqueue	*txq;
	Port	*next;
	Vevent	*events;
};

struct Ctlr {
	Pcidev	*pci;
	Vconfig	*cfg;
	u8int	*isr;
	u8int	*notify;
	u32int	notifyoffmult;
	ulong	feat[2];

	Port	port[5];
	Port	ctl;
};

static int
initport(Port *p, u32int id)
{
	int q0, q1;

	if(id == 0){
		p->
		return -1;
	}
	switch(
}

static int
initqueue(Vqueue *q, int size)
{
	uchar *p;

	/* 6c rounds structure sizes up to 8byte boundary; so sizeof cannot use here */
	q->desc = mallocalign(VdescSize*size, 16, 0, 0);
	if(q->desc == nil)
		return -1;
	p = mallocalign(VringSize + sizeof(*q->availent)*size + sizeof(*q->availevent), 2, 0, 0);
	if(p == nil){
FreeDesc:
		free(q->desc);
		q->desc = nil;
		return -1;
	}
	q->avail = (void*)p;
	p += VringSize;
	q->availent = (void*)p;
	p += sizeof(*q->availent)*size;
	q->availevent = (void*)p;
	p = mallocalign(VringSize + VusedSize*size + sizeof(*q->usedevent), 4, 0, 0);
	if(p == nil){
		free(q->avail);
		q->avail = nil;
		goto FreeDesc;
	}
	q->used = (void*)p;
	p += VringSize;
	q->usedent = (void*)p;
	p += VusedSize*size;
	q->usedevent = (void*)p;

	q->size = size;
	q->lastused = q->avail->idx = q->used->idx = 0;
	/* q->avail->flags |= VIRTQ_AVAIL_F_NO_INTERRUPT; */

	return 0;
}

static void
resetqueue(Vqueue *q)
{
	free(q->desc);
	free(q->avail);
	free(q->used);
	memset(q, 0, sizeof(*q));
}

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

static void
interrupt(Ureg*, void *arg)
{
	Ctlr *c;
	Vqueue *q;
	Vused *u;
	Vevent *e;
	int n;

	c = arg;
	if((*c->isr & 1) == 0)
		return;
	n = 0;
	q = &c->queue;
	while(q->lastused != q->used->idx){
		u = &q->usedent[q->lastused % q->size];
		/* TODO: check u->id */

		e = &c->events[u->id];
		q->availent[q->avail->idx % q->size] = u->id;
		n++;
		coherence();
		q->avail->idx++;
		q->lastused++;
	}
	if(n == 0)
		return;
	coherence();
	if(q->used->flags & Unonotify)
		return;
	*((u16int*)q->notify) = 0;
}

static void
consreset(void)
{
	Ctlr *c;
	Vconfig *cfg;
	Vqueue *q, *queue[2];
	Pcidev *p;
	int cap, n, i;

	p = nil;
	while(p = pcimatch(p, 0x1AF4, 0x1040+TypConsole)){
		if(p->rid == 0)		/* legacy/transitional; we want modern */
			continue;
		if((cap = virtiocap(p, 1)) < 0)
			continue;
		cfg = virtiomapregs(p, cap, sizeof(Vconfig));
		if(cfg == nil)
			continue;
		if((c = malloc(sizeof(*c))) == nil){
			print("virtiocons: no memory for Ctlr\n");
			break;
		}
		c->pci = p;
		c->cfg = cfg;

		c->isr = virtiomapregs(p, virtiocap(p, 3), 0);
		if(c->isr == nil){
Baddev:
			free(c);
			continue;
		}

		cap = virtiocap(p, 2);
		c->notify = virtiomapregs(p, cap, 0);
		if(c->notify == nil)
			goto Baddev;
		c->notifyoffmult = pcicfgr32(p, cap+16);

		cfg->status = 0;
		while(cfg->status != 0)
			delay(1);
		cfg->status = Acknowledge|Driver;

		/* negotiate features: VERSION_1 (bit 32) */
		cfg->devfeatsel = 1;
		if((cfg->devfeat & 1) == 0){
			print("virtiocons: VIRTIO_F_VERSION_1 missing\n");
			cfg->status |= Failed;
			goto Baddev;
		}
		c->feat[1] = cfg->devfeat;
		cfg->devfeatsel = 0;
		c->feat[0] = cfg->devfeat;
		cfg->drvfeatsel = 1;
		cfg->drvfeat = c->feat[1] & 1;		/* VERSION_1 */
		cfg->drvfeatsel = 0;
		cfg->drvfeat = Fmulti;
		cfg->status |= FeaturesOk;
		if((cfg->status & FeaturesOk) == 0){
			print("virtiocons: device rejected features\n");
			goto Baddev;
		}

		/* set up the control receive and transmit queues (index 2 + 3) */
		queue[0] = &c->ctl.rxq;
		queue[1] = &c->ctl.txq;
		for(i = 0; i < nelem(queue); i++){
			cfg->queuesel = 2+i;
			n = cfg->queuesize;
			if(n == 0 || (n & (n-1)) != 0){
				print("virtiocons: bad queue size %d\n", n);
				goto Baddev;
			}
			if(initqueue(queue[i], n) < 0)
				goto Baddev;
			q = queue[i];
			q->notify = c->notify + c->notifyoffmult * cfg->queuenotifyoff;
			coherence();
			cfg->queuedesc = PADDR(q->desc);
			cfg->queueavail = PADDR(q->avail);
			cfg->queueused = PADDR(q->used);

			c->events = malloc(sizeof(*c->events) * q->size);
			if(c->events == nil){
				resetqueue(q);
				goto Baddev;
			}
			for(i = 0; i < q->size; i++){
				q->desc[i].addr = PADDR(&c->events[i]);
				q->desc[i].len = sizeof(c->events[i]);
				q->desc[i].flags = Dwrite;
				q->desc[i].next = 0;
				q->availent[i] = i;
			}
			coherence();
			q->avail->idx = q->size;

			pcisetbme(c->pci);
			intrenable(c->pci->intl, interrupt, c, c->pci->tbdf, "virtiocons");
			coherence();
			cfg->queueenable = 1;
			cfg->status |= DriverOk;
			coherence();
			*((u16int*)q->notify) = 0;
		}
	}
}

Dev devvirtiocons = {
	'[',
	"virtiocons",

	consreset,
	devinit,
	devshutdown,
	devattach,
	devwalk,
	devstat,
	devopen,
	devcreate,
	devclose,
	devread,
	devbread,
	devwrite,
	devbwrite,
	devremove,
	devwstat,
	devpower,
	devconfig,
};
