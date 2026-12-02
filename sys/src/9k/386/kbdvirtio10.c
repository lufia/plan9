#include "u.h"
#include "../port/lib.h"
#include "mem.h"
#include "dat.h"
#include "fns.h"
#include "io.h"

#define	Image	IMAGE
#include <draw.h>
#include <memdraw.h>
#include <cursor.h>
#include "screen.h"

typedef struct Vconfig Vconfig;
typedef struct Absinfo Absinfo;
typedef struct Vinputcfg Vinputcfg;

typedef struct Vring Vring;
typedef struct Vdesc Vdesc;
typedef struct Vused Vused;
typedef struct Vevent Vevent;
typedef struct Vqueue Vqueue;

typedef struct Mouse Mouse;
typedef struct Ctlr Ctlr;

enum {
	TypInput = 18,

	/* status */
	Acknowledge	= 1,
	Driver		= 2,
	DriverOk	= 4,
	FeaturesOk	= 8,
	Failed		= 0x80,

	/* vring used flags */
	Unonotify = 1,

	/* descriptor flags */
	Dwrite = 2,

	/* struct sizes */
	AbsinfoSize = 20,
	VringSize = 4,
	VdescSize = 16,
	VusedSize = 8,
	VeventSize = 8,

	/* event type */
	Esyn = 0,
	Ekey = 1,
	Erel = 2,
	Eabs = 3,

	Synreport = 0,

	Release = 0,
	Press = 1,
	Repeat = 2,

	Mx = 0,
	My = 1,
	Mwheel = 8,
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

struct Absinfo {
	int	min;
	int	max;
	int	fuzz;
	int	flat;
	int	res;
};

/* https://docs.oasis-open.org/virtio/virtio/v1.1/cs01/virtio-v1.1-cs01.html#x1-3390008 */
struct Vinputcfg {
	u8int	sel;
	u8int	subsel;
	u8int	size;
	u8int	reserved[5];
	union {
		char	str[128];
		u8int	bitmap[128];
		Absinfo	abs;
		/* devids */
	};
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
	u16int	type;
	u16int	code;
	u32int	value;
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

enum {
	Fmouseok = 1<<0,
	Fmouseabs = 1<<1,
};

struct Mouse {
	Point	xy;
	int	buttons;
	int	wheel;
	int	changed;
	u8int	flags;

	Point	axismin;
	Point	axismax;
};

struct Ctlr {
	Pcidev	*pci;
	Vconfig	*cfg;
	Vinputcfg	*dev;
	u8int	*isr;
	u8int	*notify;
	u32int	notifyoffmult;
	ulong	feat[2];

	Vqueue	queue;
	Vevent	*events;
	Mouse	m;
};

enum {
	No = 0x00,

	/* mouse buttons */
	Left = 0x110,
	Right = 0x111,
	Middle = 0x112,
};

extern Memimage *gscreen;
extern void kbdputsc(int, int);

/*
 * Linux keycode to PS/2 set-1 code
 * https://github.com/torvalds/linux/blob/master/include/uapi/linux/input-event-codes.h
 */
static int kbmap[] =
{
[0x00]	No,   0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, /* No Esc 1 2 3 4 5 6 */
[0x08]	0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, /* 7 8 9 0 - = BS Tab */
[0x10]	0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, /* Q W E R T Y U I */
[0x18]	0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, /* O P [ ] Enter LCtrl A S */
[0x20]	0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, /* D F G H J K L ; */
[0x28]	0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f, /* ' ` LShift \ Z X C V */
[0x30]	0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, /* B N M comma . / RShift KP* */
[0x38]	0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f, /* LAlt Space Caps F1 F2 F3 F4 F5 */
[0x40]	0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, /* F6 F7 F8 F9 F10 NumLock ScrollLock KP7 */
[0x48]	0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f, /* KP8 KP9 KP- KP4 KP5 KP6 KP+ KP1 */
[0x50]	0x50, 0x51, 0x52, 0x53, No,   No,   No,   0x57, /* KP2 KP3 KP0 KP. No Zenkaku 102nd F11 */
[0x58]	0x58, 0x73, No,   No,   0x79, 0x70, 0x7b, No,   /* F12 Ro Katakana Hiragana Henkan Kana Muhenkan KPcomma */
[0x60]	0xe01c, 0xe01d, 0xe035, No, 0xe038, No, 0xe047, 0xe048, /* KPEnter RCtrl KP/ SysRq RAlt LineFeed Home Up */
[0x68]	0xe049, 0xe04b, 0xe04d, 0xe04f, 0xe050, 0xe051, 0xe052, 0xe053, /* PgUp Left Right End Down PgDown Insert Delete */
[0x70]	No,   No,   No,   No,   No,   No,   No,   No,   /* Macro Mute VolDown VolUp Power KPEqual KPPlusMinus Pause */
[0x78]	No,   No,   No,   No,   0x7d,                   /* Scale KPcomma Hangeul Hanja Yen */
};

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

static int
keytosc(u16int key, u32int state)
{
	int c;

	if(key >= nelem(kbmap) || (c=kbmap[key]) == No)
		return -1;
	if(state != Release && state != Press && state != Repeat)
		return -1;
	if(state == Release)
		c |= 0x80;
	return c;
}

static int
changebutton(int buttons, u16int b, u32int state)
{
	switch(b<<16 | (state&0xffff)){
	case Left<<16 | Press:
		return buttons | (1<<0);
	case Left<<16 | Release:
		return buttons & ~(1<<0);
	case Middle<<16 | Press:
		return buttons | (1<<1);
	case Middle<<16 | Release:
		return buttons & ~(1<<1);
	case Right<<16 | Press:
		return buttons | (1<<2);
	case Right<<16 | Release:
		return buttons & ~(1<<2);
	default:
		return buttons;
	}
}

static void
movemouse(Mouse *m)
{
	int sc;

	if(m->changed){
		if(m->flags & Fmouseabs){
			if((m->flags&Fmouseok) == 0){
				m->xy = mousexy();
				m->flags |= Fmouseok;
			}
			mousetrackpos(m->xy.x, m->xy.y, m->buttons, TK2MS(sys->ticks));
		}else{
			mousetrack(m->xy.x, m->xy.y, m->buttons, TK2MS(sys->ticks));
			m->xy = Pt(0, 0);
		}
		m->changed = 0;
	}

	while(m->wheel != 0){
		if(m->wheel > 0){
			sc = 1<<3;
			m->wheel--;
		}else{
			sc = 1<<4;
			m->wheel++;
		}
		mousetrack(0, 0, m->buttons|sc, TK2MS(sys->ticks));
		mousetrack(0, 0, m->buttons, TK2MS(sys->ticks));
	}
}

/* https://github.com/qemu/qemu/blob/1774f2209b91274da1b83294a08ae1ab08995cd6/ui/input.c#L490-L506 */
static int
screenpos(int axis, int axismin, int axismax, int screenmin, int screenmax)
{
	vlong n, axissize, screensize;

	if(axis < axismin)
		axis = axismin;
	if(axis > axismax)
		axis = axismax;

	axissize = (vlong)axismax - axismin;
	screensize = (vlong)screenmax - screenmin - 1;
	n = (vlong)axis - axismin;
	return screenmin + (n*screensize)/axissize;
}

static void
interrupt(Ureg*, void *arg)
{
	Ctlr *c;
	Vqueue *q;
	Vused *u;
	Vevent *e;
	int sc, n;

	c = arg;
	if((*c->isr & 1) == 0)
		return;
	n = 0;
	q = &c->queue;
	while(q->lastused != q->used->idx){
		u = &q->usedent[q->lastused % q->size];
		/* TODO: check u->id */

		e = &c->events[u->id];
		switch(e->type){
		case Esyn:
			switch(e->code){
			case Synreport:
				movemouse(&c->m);
				break;
			}
			break;
		case Ekey:
			switch(e->code){
			case Left:
			case Middle:
			case Right:
				c->m.buttons = changebutton(c->m.buttons, e->code, e->value);
				c->m.changed = 1;
				break;
			default:
				sc = keytosc(e->code, e->value);
				if(sc < 0)
					break;
				if(((sc>>8)&0xff) == 0xe0)
					kbdputsc(0xe0, 1);
				sc &= 0xff;
				kbdputsc(sc, 1);
				break;
			}
			break;
		case Erel:
			switch(e->code){
			case Mx:
				c->m.xy.x += (int)e->value;
				c->m.changed = 1;
				break;
			case My:
				c->m.xy.y += (int)e->value;
				c->m.changed = 1;
				break;
			case Mwheel:
				c->m.wheel = (int)e->value;
				break;
			}
			break;
		case Eabs:
			if((c->m.flags & Fmouseok) == 0){
				c->m.xy = mousexy();
				c->m.flags |= Fmouseok;
			}
			if(gscreen == nil)
				break;
			switch(e->code){
			case Mx:
				c->m.xy.x = screenpos((int)e->value, c->m.axismin.x, c->m.axismax.x, gscreen->clipr.min.x, gscreen->clipr.max.x);
				c->m.changed = 1;
				break;
			case My:
				c->m.xy.y = screenpos((int)e->value, c->m.axismin.y, c->m.axismax.y, gscreen->clipr.min.y, gscreen->clipr.max.y);
				c->m.changed = 1;
				break;
			}
			break;
		}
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

void
kbdvirtio10link(void)
{
	Ctlr *c;
	Vconfig *cfg;
	Vqueue *q;
	Pcidev *p;
	int cap, n, i;

	p = nil;
	while(p = pcimatch(p, 0x1AF4, 0x1040+TypInput)){
		if(p->rid == 0)		/* legacy/transitional; we want modern */
			continue;
		if((cap = virtiocap(p, 1)) < 0)
			continue;
		cfg = virtiomapregs(p, cap, sizeof(Vconfig));
		if(cfg == nil)
			continue;
		if((c = malloc(sizeof(*c))) == nil){
			print("kbdvirtio10: no memory for Ctlr\n");
			break;
		}
		c->pci = p;
		c->cfg = cfg;

		c->dev = virtiomapregs(p, virtiocap(p, 4), 0);
		if(c->dev == nil){
Baddev:
			free(c);
			continue;
		}

		c->isr = virtiomapregs(p, virtiocap(p, 3), 0);
		if(c->isr == nil)
			goto Baddev;

		cap = virtiocap(p, 2);
		c->notify = virtiomapregs(p, cap, 0);
		if(c->notify == nil)
			goto Baddev;
		c->notifyoffmult = pcicfgr32(p, cap+16);

		cfg->status = 0;
		while(cfg->status != 0)
			delay(1);
		cfg->status = Acknowledge|Driver;

		/* negotiate features: VERSION_1 (bit 32) and the mount tag */
		cfg->devfeatsel = 1;
		if((cfg->devfeat & 1) == 0){
			print("kbdvirtio10: VIRTIO_F_VERSION_1 missing\n");
			cfg->status |= Failed;
			goto Baddev;
		}
		c->feat[1] = cfg->devfeat;
		cfg->devfeatsel = 0;
		c->feat[0] = cfg->devfeat;
		cfg->drvfeatsel = 1;
		cfg->drvfeat = c->feat[1] & 1;		/* VERSION_1 */
		cfg->drvfeatsel = 0;
		cfg->drvfeat = 0;
		cfg->status |= FeaturesOk;
		if((cfg->status & FeaturesOk) == 0){
			print("kbdvirtio10: device rejected features\n");
			goto Baddev;
		}

		/* abs info */
		c->dev->sel = 0x12;
		c->dev->subsel = Mx;
		coherence();
		if(c->dev->size >= AbsinfoSize){
			c->m.axismin.x = c->dev->abs.min;
			c->m.axismax.x = c->dev->abs.max;
			c->m.flags |= Fmouseabs;
		}
		c->dev->sel = 0x12;
		c->dev->subsel = My;
		coherence();
		if(c->dev->size >= AbsinfoSize){
			c->m.axismin.y = c->dev->abs.min;
			c->m.axismax.y = c->dev->abs.max;
			c->m.flags |= Fmouseabs;
		}

		/* set up the event queue (index 0) */
		cfg->queuesel = 0;
		n = cfg->queuesize;
		if(n == 0 || (n & (n-1)) != 0){
			print("kbdvirtio10: bad queue size %d\n", n);
			goto Baddev;
		}
		if(initqueue(&c->queue, n) < 0)
			goto Baddev;
		q = &c->queue;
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
		intrenable(c->pci->intl, interrupt, c, c->pci->tbdf, "kbdvirtio10");
		coherence();
		cfg->queueenable = 1;
		cfg->status |= DriverOk;
		coherence();
		*((u16int*)q->notify) = 0;
	}
}
