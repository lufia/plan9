#include <u.h>
#include <libc.h>
#include <regexp.h>

void
main(void)
{
	Resub rs[10];
	Reprog *p;
	char *s;

	p = regcomp("[^a-z]");
	s = "\n";
	if(regexec(p, s, rs, 10))
		print("%s %lux %lux %lux\n", s, s, rs[0].sp, rs[0].ep);
	s = "0";
	if(regexec(p, s, rs, 10))
		print("%s %lux %lux %lux\n", s, s, rs[0].sp, rs[0].ep);
	exits(nil);
}
