#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "js.h"
static void pr(void *u, const char *s, int n){ fwrite(s,1,n,stdout); }
int main(int c, char **v){ FILE *f=fopen(v[1],"rb"); fseek(f,0,2); long n=ftell(f); rewind(f); char *b=malloc(n+1); if(fread(b,1,n,f)){} b[n]=0;
 js_host_t h={0}; h.print=pr; js_t *j=js_new(64<<20,&h); char err[300], res[300];
 if(!js_run(j,b,n,res,300,err,300)) printf("ERREUR: %s\n",err); js_free(j);}
