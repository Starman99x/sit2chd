/* sit2chd: Mac game archives -> bootable CHDs.  GPL v2 (links libhfs). */
#include <ctype.h>
#include <time.h>
#include <stdarg.h>
#include <setjmp.h>
#include "plat.h"
#include "hfs.h"
#include "data.h"
#include "macroman.h"

static char *tmpdir; static int pause_end; static hfsvol*vol;
static jmp_buf skip; static int in_job; static const char*partial,*partial_dir;
static void cleanup(void){
  static int busy; if(vol&&!busy){busy=1;hfs_umount(vol);busy=0;} vol=0; /* release disk.raw so it can be deleted */
  if(tmpdir){walk(tmpdir,1);tmpdir=0;}
  if(partial){remove_u(partial);partial=0;}
  if(partial_dir){walk(partial_dir,1);partial_dir=0;}}
static void finish(int rc){
  cleanup();
  if(pause_end){printf("\nPress Enter to close.");fflush(stdout);getchar();}
  exit(rc);}
static void die(const char*fmt,...){va_list a;va_start(a,fmt);printf("ERROR: ");vprintf(fmt,a);printf("\n");va_end(a);
  if(in_job)longjmp(skip,1);finish(1);}
static char *fmt(const char*f,...){va_list a;va_start(a,f);int n=vsnprintf(0,0,f,a);va_end(a);char*s=malloc(n+1);va_start(a,f);vsnprintf(s,n+1,f,a);va_end(a);return s;}
static unsigned char *slurp(const char*p,size_t*len){
  FILE*f=ufopen(p,"rb");if(!f)die("cannot read %s",p);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
  unsigned char*b=malloc(n+1);if(!b||fread(b,1,n,f)!=(size_t)n)die("cannot read %s",p);b[n]=0;fclose(f);*len=n;return b;}
static uint32_t be32(const unsigned char*p){return (uint32_t)p[0]<<24|p[1]<<16|p[2]<<8|p[3];}
static void put16(unsigned char*p,unsigned v){p[0]=v>>8;p[1]=v;}
static void put32(unsigned char*p,uint32_t v){put16(p,v>>16);put16(p+2,v);}

/* ---- minimal JSON ---- */
typedef struct J{char*key,*str;double num;struct J*child,*next;}J;
static const char*js;
static void ws(void){while(*js&&isspace((unsigned char)*js))js++;}
static unsigned hex4(void){unsigned v=0;for(int i=0;i<4&&*js;i++,js++)v=v*16+(isdigit((unsigned char)*js)?*js-'0':(tolower((unsigned char)*js)-'a'+10));return v;}
static char*jstring(void){
  char*o=malloc(strlen(js)+1),*w=o;js++;
  while(*js&&*js!='"'){
    if(*js!='\\'){*w++=*js++;continue;}
    js++;char c=*js++;
    if(c=='n')*w++='\n';else if(c=='r')*w++='\r';else if(c=='t')*w++='\t';else if(c=='b')*w++='\b';else if(c=='f')*w++='\f';
    else if(c=='u'){unsigned u=hex4();if(u>=0xD800&&u<0xDC00&&js[0]=='\\'&&js[1]=='u'){js+=2;u=0x10000+((u-0xD800)<<10)+(hex4()-0xDC00);}
      if(u<0x80)*w++=u;else if(u<0x800){*w++=0xC0|u>>6;*w++=0x80|(u&63);}
      else if(u<0x10000){*w++=0xE0|u>>12;*w++=0x80|(u>>6&63);*w++=0x80|(u&63);}
      else{*w++=0xF0|u>>18;*w++=0x80|(u>>12&63);*w++=0x80|(u>>6&63);*w++=0x80|(u&63);}}
    else *w++=c;}
  if(*js)js++;*w=0;return realloc(o,w-o+1);}
static J*jvalue(void){
  J*j=calloc(1,sizeof*j);ws();
  if(*js=='{'||*js=='['){int obj=*js=='{';js++;J**tail=&j->child;
    for(;;){ws();if(*js=='}'||*js==']'){js++;break;}if(!*js)die("bad archive listing");
      char*k=0;if(obj){k=jstring();ws();if(*js==':')js++;}
      J*c=jvalue();c->key=k;*tail=c;tail=&c->next;ws();if(*js==',')js++;}}
  else if(*js=='"')j->str=jstring();
  else if(!strncmp(js,"true",4)){j->num=1;js+=4;}else if(!strncmp(js,"false",5))js+=5;else if(!strncmp(js,"null",4))js+=4;
  else{char*e;j->num=strtod(js,&e);if(e==js)die("bad archive listing");js=e;}
  return j;}
static J*get(J*o,const char*k){for(J*c=o->child;c;c=c->next)if(c->key&&!strcmp(c->key,k))return c;return 0;}
static double num(J*o,const char*k){J*c=get(o,k);return c?c->num:0;}

/* UTF-8 -> Mac Roman; ':' is the Mac path separator */
static char*mac(const char*u,int limit){
  const unsigned char*s=(const unsigned char*)u;char*o=malloc(strlen(u)+1);int n=0;
  while(*s){unsigned c=*s++;int more=c>=0xF0?3:c>=0xE0?2:c>=0xC0?1:0;if(more)c&=0x3F>>more;while(more--&&*s)c=c<<6|(*s++&63);
    int m='?';if(c<128)m=c==':'?'-':c;else for(int i=0;i<128;i++)if(MR[i]==c){m=128+i;break;}
    o[n++]=m;}
  if(n>limit){printf("  note: name shortened: %s\n",u);n=limit;}o[n]=0;return o;}

typedef struct{char*path;unsigned char*data,*rsrc;size_t dlen,rlen;char type[5],creator[5];int flags,isdir;uint32_t date;}File;
static File*files;static int nfiles;
static File*entry(const char*path,int isdir){
  for(int i=0;i<nfiles;i++)if(files[i].isdir==isdir&&!strcmp(files[i].path,path))return &files[i];
  files=realloc(files,(nfiles+1)*sizeof*files);File*f=&files[nfiles++];memset(f,0,sizeof*f);
  f->path=strdup(path);f->isdir=isdir;strcpy(f->type,"????");strcpy(f->creator,"????");return f;}

static char*unar_path,*chdman_path; /* from sit2chd.ini: a folder, or the program itself */
static char*from_ini(const char*v){
  char*s=strdup(v);while(*s==' '||*s=='"')s++;
  size_t n=strlen(s);while(n&&(s[n-1]==' '||s[n-1]=='"'||s[n-1]=='\\'||s[n-1]=='/'))s[--n]=0;
  if(!*s)return 0;
  int abs=*s=='/'||*s=='\\'||s[1]==':';return abs?s:fmt("%s" SEP "%s",exe_dir(),s);}
static char*tool(const char*name){
  int cd=!strcmp(name,"chdman");const char*set=cd?chdman_path:unar_path;
  char*file=fmt("%s" EXE,name),*hit=0;
  if(set){
    size_t n=strlen(set),m=strlen(file);
    if(n>=m&&!strcmp(set+n-m,file)&&exists(set))return strdup(set);
    if((hit=find_file(set,file,0)))return hit;
    printf("  note: %s not found in %s; searching the sit2chd folder\n",file,set);}
  if((hit=find_file(exe_dir(),file,0)))return hit;
#ifdef _WIN32
  die("%s not found. Set %s in sit2chd.ini, or put it in the sit2chd folder or a subfolder.",file,cd?"chdman":"unarchiver");
#endif
  return strdup(name);}
static void must(char**argv){if(run(argv,0))die("%s failed (see messages above)",argv[0]);}

/* unpack entry by entry, so Windows never needs to represent Mac names */
static void read_archive(const char*archive){
  char*list=fmt("%s" SEP "list.json",tmpdir);
  char*a[]={tool("lsar"),"-j",(char*)archive,0};if(run(a,list))die("lsar could not read the archive");
  size_t n;js=(char*)slurp(list,&n);J*root=jvalue(),*c=get(root,"lsarContents");
  if(!c)die("no file list in archive");
  char*unar=tool("unar");
  for(J*e=c->child;e;e=e->next){
    J*nm=get(e,"XADFileName");if(!nm||!nm->str)continue;
    char*p=nm->str;while(*p=='/')p++;while(*p&&p[strlen(p)-1]=='/')p[strlen(p)-1]=0;
    const char*base=strrchr(p,'/');base=base?base+1:p;
    if(!*p||!strcmp(base,".DS_Store")||!strncmp(p,"__MACOSX",8))continue;
    if(num(e,"XADIsDirectory")){entry(p,1);continue;}
    File*f=entry(p,0);
    uint32_t t=num(e,"XADFileType"),cr=num(e,"XADFileCreator");
    if(t)put32((unsigned char*)f->type,t);if(cr)put32((unsigned char*)f->creator,cr);
    f->flags|=(int)num(e,"XADFinderFlags");
    if(!num(e,"XADFileSize"))continue;
    int idx=num(e,"XADIndex");char*out=fmt("%s" SEP "e%d",tmpdir,idx);mkdir_u(out);
    char*u[]={unar,"-q","-D","-forks","visible","-o",out,"-i",(char*)archive,fmt("%d",idx),0};must(u);
    char*got=walk(out,0);if(!got)die("could not unpack %s",p);
    size_t len;unsigned char*b=slurp(got,&len);
    if(num(e,"XADIsResourceFork")){
      if(len>26&&be32(b)==0x00051607){unsigned char*r=0;size_t rl=0;
        for(int i=0;i<(b[24]<<8|b[25])&&38u+12*i<=len;i++){unsigned char*d=b+26+12*i;
          if(be32(d)==2&&(uint64_t)be32(d+4)+be32(d+8)<=len){r=b+be32(d+4);rl=be32(d+8);}}
        f->rsrc=r;f->rlen=rl;}
      else{f->rsrc=b;f->rlen=len;}
    }else{f->data=b;f->dlen=len;}
    walk(out,1);
  }
}

/* resource fork with one 'alis' record, like Finder's Make Alias */
static size_t alias_rsrc(unsigned char*out,const char*vol,uint32_t voldate,uint32_t parid,const char*parent,
                         uint32_t id,const char*name,uint32_t date,const char*creator,const char*full){
  unsigned char*d=out+256,*r=d+4;memset(out,0,2048);
  put16(r+6,2);r[10]=strlen(vol);memcpy(r+11,vol,strlen(vol));put32(r+38,voldate);memcpy(r+42,"BD",2);
  put32(r+46,parid);r[50]=strlen(name);memcpy(r+51,name,strlen(name));put32(r+114,id);put32(r+118,date);
  memcpy(r+122,"APPL",4);memcpy(r+126,creator,4);put16(r+130,0xFFFF);put16(r+132,0xFFFF);
  size_t n=150;const char*tag[2]={parent,full};
  for(int i=0;i<2;i++){size_t l=strlen(tag[i]);put16(r+n,i*2);put16(r+n+2,l);memcpy(r+n+4,tag[i],l);n+=4+l+(l&1);}
  put16(r+n,0xFFFF);n+=4;put16(r+4,n);put32(d,n);
  size_t dl=n+4;unsigned char*m=d+dl;
  put32(out,256);put32(out+4,256+dl);put32(out+8,dl);put32(out+12,50);memcpy(m,out,16);
  put16(m+24,28);put16(m+26,50);memcpy(m+30,"alis",4);put16(m+36,10);put16(m+40,0xFFFF);
  return 256+dl+50;}

static hfsvolent info;
static uint32_t mount_template(const char*raw){
  int n=hfs_nparts(raw);
  for(int p=n>0?1:0;p<=(n>0?n:0);p++){
    if(!(vol=hfs_mount(raw,p,HFS_MODE_RDWR)))continue;
    if(hfs_vstat(vol,&info))die("%s",hfs_error);
    if(info.blessed){
      FILE*f=ufopen(raw,"rb");unsigned char b[512];long start=0;
      if(n>0){if(fseek(f,512,SEEK_SET)||fread(b,1,512,f)!=512)die("bad partition map");
        int count=be32(b+4),seen=0;
        for(int i=1;i<=count;i++){fseek(f,(long)i*512,SEEK_SET);if(fread(b,1,512,f)!=512)break;
          if(!strncmp((char*)b+48,"Apple_HFS",32)&&++seen==p){start=(long)be32(b+8)*512;break;}}}
      fseek(f,start+1024,SEEK_SET);if(fread(b,1,512,f)!=512)die("cannot read volume header");fclose(f);
      return be32(b+2);}
    hfs_umount(vol);vol=0;}
  die("no bootable HFS volume on the template disk");return 0;}

static int statp(const char*p,hfsdirent*e){return !hfs_stat(vol,p,e);}
static uint32_t put(const char*p,const char*type,const char*creator,int flags,const void*data,size_t dl,const void*rsrc,size_t rl){
  hfsfile*f=hfs_create(vol,p,type,creator);if(!f)die("Mac disk write failed: %s",hfs_error);
  for(int k=0;k<2;k++){const void*b=k?rsrc:data;size_t n=k?rl:dl;if(!n)continue;
    if(hfs_setfork(f,k)||hfs_write(f,b,n)!=(unsigned long)n)die("Mac disk write failed (disk full?): %s",hfs_error);
    char*check=malloc(n);
    if(hfs_seek(f,0,HFS_SEEK_SET)==(unsigned long)-1||hfs_read(f,check,n)!=(unsigned long)n||memcmp(check,b,n))die("verify failed");
    free(check);}
  hfsdirent e;time_t now=time(0);
  if(hfs_close(f)||!statp(p,&e))die("Mac disk write failed: %s",hfs_error);
  e.fdflags=flags;e.crdate=e.mddate=now;if(hfs_setattr(vol,p,&e))die("%s",hfs_error);
  return d_mtime(now);}

/* "Volume:a:b" from a '/' path */
static char*target(const char*prefix,const char*path){
  char*s=fmt("%s",info.name),*full=fmt("%s%s%s",prefix,*prefix&&*path?"/":"",path);
  for(char*p=strtok(full,"/");p;p=strtok(0,"/"))s=fmt("%s:%s",s,mac(p,31));
  return s;}
static void mkdirs(const char*t){ /* create t and any missing parents */
  char*s=strdup(t);char*c=strchr(s,':');
  while(c){c=strchr(c+1,':');if(c)*c=0;hfsdirent e;
    if(!statp(s,&e)&&hfs_mkdir(vol,s))die("cannot create folder: %s",hfs_error);if(c)*c=':';}}

static const char*basen(const char*p){const char*a=strrchr(p,'/'),*b=strrchr(p,'\\');if(b>a)a=b;return a?a+1:p;}
static char*dirn(const char*p){char*s=strdup(p);s[basen(p)-p>0?basen(p)-p-1:0]=0;return s;}
static void clean(const char*s,char*o){int n=0;for(;*s&&n<255;s++)if(isalnum((unsigned char)*s))o[n++]=tolower((unsigned char)*s);o[n]=0;}

static File*pick_app(const char*wanted,const char*stem){
  File*apps[64];int n=0,hits=0;File*hit=0;char s[256],a[256];clean(stem,s);
  for(int i=0;i<nfiles&&n<64;i++)if(!files[i].isdir&&!memcmp(files[i].type,"APPL",4)){
    if(wanted){clean(wanted,a);char b[256];clean(basen(files[i].path),b);if(strcmp(a,b))continue;}
    apps[n++]=&files[i];}
  if(!n)die("no matching Mac application in the archive (installer-only or unusual packaging?)");
  if(n==1)return apps[0];
  for(int i=0;i<n;i++){clean(basen(apps[i]->path),a);if(*a&&strstr(s,a)){hit=apps[i];hits++;}}
  if(hits==1)return hit;
  for(int i=0;i<n;i++)printf("  %d. %s\n",i+1,apps[i]->path);
  printf("Which one starts the game? ");fflush(stdout);
  char line[32];int c=fgets(line,sizeof line,stdin)?atoi(line):0;
  if(c<1||c>n)die("no application chosen");return apps[c-1];}

static char*ask_path(void){ /* a path typed or dropped into the window, quotes removed */
  char*p=0;
#ifdef _WIN32
  wchar_t w[2048];DWORD got=0;
  if(ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE),w,2047,&got,0)){w[got]=0;p=U(w);}
#endif
  if(!p){p=calloc(1,8192);if(!fgets(p,8191,stdin))*p=0;}
  p[strcspn(p,"\r\n")]=0;
  return p;}

static int mode; /* 0 autolaunch, 1 desktop, 2 extract */
static int uncompressed; /* build a writable CHD */
static int is_chd(const char*p){
  size_t n=strlen(p);if(n<4)return 0;const char*e=p+n-4;
  return e[0]=='.'&&tolower((unsigned char)e[1])=='c'&&tolower((unsigned char)e[2])=='h'&&tolower((unsigned char)e[3])=='d';}
/* 1 = uncompressed standalone CHD, 0 = already compressed, -1 = not usable */
static int chd_kind(const char*p){
  unsigned char h[124];FILE*f=ufopen(p,"rb");if(!f)return -1;size_t n=fread(h,1,sizeof h,f);fclose(f);
  if(n!=sizeof h||memcmp(h,"MComprHD",8)||be32(h+12)!=5)return -1;
  for(int i=104;i<124;i++)if(h[i])return -1; /* a diff that needs its parent */
  return be32(h+16)==0;}
/* a numbered question; Enter picks 1 */
static int choose(const char*const*options,int n){
  for(;;){
    for(int i=0;i<n;i++)printf("%d. %s\n",i+1,options[i]);
    printf("Choose [1]: ");fflush(stdout);
    char*a=ask_path();while(*a==' ')a++;
    if(!*a){return 0;}
    int c=atoi(a);if(c>=1&&c<=n)return c-1;
    printf("Please type a number from 1 to %d.\n",n);}}
static int supported(const char*p){
  const char*d=strrchr(basen(p),'.');if(!d||strlen(d)!=4)return 0;char e[5]={0};
  for(int i=0;i<4;i++)e[i]=tolower((unsigned char)d[i]);
  return !strcmp(e,".sit")||!strcmp(e,".hqx")||!strcmp(e,".bin")||!strcmp(e,".cpt");}
static char**jobs;static int njobs,found_in_dir;
static void add_job(char*p){jobs=realloc(jobs,(njobs+1)*sizeof*jobs);jobs[njobs++]=p;}
static void add_supported(char*p){if(supported(p)){add_job(p);found_in_dir++;}}
static int by_name(const void*a,const void*b){return strcmp(*(char*const*)a,*(char*const*)b);}
static int bad_inputs;
static void add_input(const char*in){ /* a file, or a folder of archives */
  char*p=fullpath(in);size_t n=strlen(p);while(n>3&&(p[n-1]=='/'||p[n-1]=='\\'))p[--n]=0;
  int first=njobs;found_in_dir=0;
  if(list_dir(p,add_supported)){
    qsort(jobs+first,njobs-first,sizeof*jobs,by_name);
    if(!found_in_dir){printf("ERROR: no .sit .hqx .bin or .cpt files in %s\n",p);bad_inputs++;}}
  else if(!exists(p)){printf("ERROR: no such file or folder: %s\n",p);bad_inputs++;}
  else if(!supported(p)&&!is_chd(p)){printf("ERROR: unsupported format: %s\n",p);bad_inputs++;}
  else add_job(p);}
static void add_line(char*line){ /* one pasted path, or several quoted ones */
  char*w=strdup(line);while(*w==' ')w++;size_t n=strlen(w);while(n&&w[n-1]==' ')w[--n]=0;
  if(n>1&&w[0]=='"'&&w[n-1]=='"'&&!memchr(w+1,'"',n-2)){w[n-1]=0;w++;}
  if(!*w)return;
  if(!strchr(w,'"')&&exists(w)){add_input(w);return;}
  while(*w){while(*w==' ')w++;if(!*w)break;
    char q=*w=='"'?'"':' ';if(q=='"')w++;char*e=strchr(w,q);if(e)*e=0;if(*w)add_input(w);if(!e)break;w=e+1;}}
static void mkpath(const char*path){
  char*s=strdup(path);
  for(char*p=s+1;*p;p++)if(*p=='/'||*p=='\\'){char c=*p;*p=0;mkdir_u(s);*p=c;}
  mkdir_u(s);}

static void extract(const char*archive,const char*dir){
  printf("Extracting...\n");fflush(stdout);
  mkdir_u(dir);partial_dir=dir;
  char*u[]={tool("unar"),"-q","-D","-forks","visible","-o",(char*)dir,(char*)archive,0};must(u);
  partial_dir=0;}

static void compress_chd(const char*in,const char*out){
  printf("Compressing...\n");fflush(stdout);
  partial=out;
  char*c[]={tool("chdman"),"copy","-c","lzma,zlib,huff,flac","-i",(char*)in,"-o",(char*)out,0};must(c);
  partial=0;}

static void convert(const char*archive,const char*template,const char*chd,const char*stem,const char*app){
  files=0;nfiles=0;
  if(!(tmpdir=make_tmp()))die("cannot create a temporary folder");
  printf("Unpacking archive...\n");fflush(stdout);read_archive(archive);
  File*start=0;
  if(mode==0){start=pick_app(app,stem);
  char low[256];clean(basen(start->path),low);if(strstr(low,"install"))printf("  WARNING: this looks like an installer\n");}
  printf("Opening template disk...\n");fflush(stdout);
  char*raw=fmt("%s" SEP "disk.raw",tmpdir),*chdman=tool("chdman");
  char*x[]={chdman,"extracthd","-i",template,"-o",raw,0};must(x);
  uint32_t voldate=mount_template(raw);

  /* wrap loose files in a folder named after the archive */
  int wrapped=1;size_t tl=0;const char*top=0;
  for(int i=0;i<nfiles;i++){const char*p=files[i].path,*s=strchr(p,'/');size_t l=s?(size_t)(s-p):strlen(p);
    if(!top){top=p;tl=l;}else if(l!=tl||strncmp(p,top,l))wrapped=0;
    if(!s&&!files[i].isdir)wrapped=0;}
  char*prefix=wrapped?strdup(""):strdup(stem);for(char*p=prefix;*p;p++)if(*p=='/'||*p=='\\')*p='-';
  char*rootname=wrapped?fmt("%.*s",(int)tl,top):strdup(prefix);
  hfsdirent e;
  if(mode==1){ /* items inside the invisible "Desktop Folder" show on the Mac desktop */
    char*desk=target("Desktop Folder","");
    if(!statp(desk,&e)){mkdirs(desk);if(statp(desk,&e)){e.fdflags|=0x4000;hfs_setattr(vol,desk,&e);}}
    prefix=*prefix?fmt("Desktop Folder/%s",prefix):strdup("Desktop Folder");
    rootname=fmt("Desktop Folder/%s",rootname);}
  if(statp(target(rootname,""),&e))die("the template already has \"%s\"",rootname);
  size_t need=0;for(int i=0;i<nfiles;i++)need+=files[i].dlen+files[i].rlen;
  if(need>info.freebytes)die("template needs %u MB free",(unsigned)(need/1048576+1));

  printf("Copying files...\n");fflush(stdout);
  if(*prefix)mkdirs(target(prefix,""));
  for(int i=0;i<nfiles;i++){File*f=&files[i];char*t=target(prefix,f->path);
    if(f->isdir){mkdirs(t);continue;}
    char*up=strdup(t);*strrchr(up,':')=0;if(strchr(up,':'))mkdirs(up);
    if(statp(t,&e))die("two files end up with the same Mac name: %s",f->path);
    f->date=put(t,f->type,f->creator,f->flags&~0x0100,f->data,f->dlen,f->rsrc,f->rlen);}

  if(mode==0){
  printf("Setting the game to start at boot...\n");
  unsigned long id=info.blessed;char part[64],*sys=strdup("");
  while(id>1){if(hfs_dirinfo(vol,&id,part))die("%s",hfs_error);sys=*sys?fmt("%s:%s",part,sys):strdup(part);}
  char*startup=fmt("%s:Startup Items",sys);mkdirs(startup);
  char*full=target(prefix,start->path),*up=strdup(full);*strrchr(up,':')=0;
  const char*leaf=strrchr(full,':')+1,*parent=strrchr(up,':')?strrchr(up,':')+1:up;
  if(!strchr(up,':'))up=fmt("%s:",up);
  hfsdirent pe,ae;if(!statp(up,&pe)||!statp(full,&ae))die("%s",hfs_error);
  if(strlen(full)>900)die("folder path too long");
  unsigned char alias[2048];
  size_t al=alias_rsrc(alias,info.name,voldate,pe.cnid,parent,ae.cnid,leaf,start->date,start->creator,full);
  char*link=fmt("%s:%s",startup,leaf);if(statp(link,&e))die("Startup Items already holds \"%s\"",leaf);
  put(link,"adrp",start->creator,0x8000,0,0,alias,al);
  }
  if(hfs_umount(vol))die("%s",hfs_error);
  vol=0;

  printf("Compressing to CHD...\n");fflush(stdout);
  partial=chd;
  char*c[]={chdman,"createhd","-i",raw,"-o",(char*)chd,0,0,0};
  if(uncompressed){c[6]="-c";c[7]="none";}
  must(c);
  partial=0;
}

static char*from_base(const char*v){ /* command line paths are relative to where you are */
  return fullpath(v);}

static int real_main(int argc,char**argv){
  char*template=0,*output=0,*app=0,*name=0,*modes=0,*comp=0,line_[2048];
  FILE*ini=ufopen(fmt("%s" SEP "sit2chd.ini",exe_dir()),"rb");
  while(ini&&fgets(line_,sizeof line_,ini)){
    char*p=line_;if(!strncmp(p,"\xEF\xBB\xBF",3))p+=3;p[strcspn(p,"\r\n")]=0;char*v=strchr(p,'=');
    if(*p==';'||!v)continue;*v++=0;
    if(!strcmp(p,"template"))template=from_ini(v);else if(!strcmp(p,"output"))output=from_ini(v);
    else if(!strcmp(p,"unarchiver"))unar_path=from_ini(v);else if(!strcmp(p,"chdman"))chdman_path=from_ini(v);}
  if(ini)fclose(ini);
  int ninputs=0;char**inputs=malloc(argc*sizeof*inputs);
  for(int i=1;i<argc;i++){
    char**o=!strcmp(argv[i],"--template")?&template:!strcmp(argv[i],"--output")?&output:
            !strcmp(argv[i],"--mode")?&modes:!strcmp(argv[i],"--compress")?&comp:!strcmp(argv[i],"--app")?&app:!strcmp(argv[i],"--name")?&name:0;
    if(o&&i+1<argc){*o=argv[++i];if(o==&template||o==&output)*o=from_base(*o);}else inputs[ninputs++]=argv[i];}
  for(int i=0;i<ninputs;i++)add_input(inputs[i]);
  if(!ninputs){
    printf("Drop or paste a file or folder path (.sit .hqx .bin .cpt .chd), then press Enter:\n> ");fflush(stdout);
    add_line(ask_path());}
  if(!njobs){printf("Nothing to convert.\n");finish(1);}
  int archives=0;for(int k=0;k<njobs;k++)if(!is_chd(jobs[k]))archives++;
  if(modes){for(char*p=modes;*p;p++)*p=tolower((unsigned char)*p);
    if(!strcmp(modes,"autolaunch"))mode=0;else if(!strcmp(modes,"desktop"))mode=1;else if(!strcmp(modes,"extract"))mode=2;
    else die("unknown mode \"%s\": use autolaunch, desktop or extract",modes);}
  else if(archives){static const char*const m[]={"Auto launch","Desktop, no auto launch","Extract only"};printf("\n");mode=choose(m,3);}
  if(comp){if(!strcmp(comp,"yes"))uncompressed=0;else if(!strcmp(comp,"no"))uncompressed=1;else die("--compress takes yes or no");}
  else if(archives&&mode!=2){static const char*const c[]={"Compressed CHD (ready to play)","Uncompressed CHD (for installing)"};printf("\n");uncompressed=choose(c,2);}
  int needs_template=archives&&mode!=2;
  if(needs_template&&!template)die("no template set; set template= in sit2chd.ini");
  if(needs_template&&!exists(template))die("template not found: %s (check template= in sit2chd.ini)",template);
  if(name&&njobs>1)die("--name only works with a single file");
  if(!output)output=fmt("%s" SEP "output",exe_dir());
  mkpath(output);if(!exists(output))die("cannot create the output folder: %s",output);
  if(archives){tool("unar");if(mode!=2)tool("lsar");}
  if(needs_template||archives<njobs)tool("chdman");

  static int done,failed,skipped,i; /* static: must survive longjmp */
  for(i=0;i<njobs;i++){
    char*stem=strdup(name?name:basen(jobs[i]));if(!name){char*d=strrchr(stem,'.');if(d&&d!=stem)*d=0;}
    int packing=is_chd(jobs[i]);
    char*chd=fmt(!packing&&mode==2?"%s" SEP "%s":!packing&&uncompressed?"%s" SEP "%s.work.chd":"%s" SEP "%s.chd",output,stem);
    if(packing){ /* Name.work.chd becomes Name.chd; never write over an existing file */
      size_t l=strlen(stem);if(l>5&&!strcmp(stem+l-5,".work"))stem[l-5]=0;
      chd=fmt("%s" SEP "%s.chd",output,stem);
      if(exists(chd))chd=fmt("%s" SEP "%s-compressed.chd",output,stem);}
    printf("\n[%d/%d] %s\n",i+1,njobs,basen(jobs[i]));
    if(packing&&chd_kind(jobs[i])==0){printf("Skipped: already compressed\n");skipped++;continue;}
    if(packing&&chd_kind(jobs[i])<0){printf("ERROR: not a standalone CHD (damaged, unsupported, or a diff file)\n");failed++;continue;}
    if(exists(chd)){printf("Skipped: %s already exists\n",chd);skipped++;continue;}
    in_job=1;
    if(!setjmp(skip)){if(packing)compress_chd(jobs[i],chd);else if(mode==2)extract(jobs[i],chd);else convert(jobs[i],template,chd,stem,app);printf("Done: %s\n",chd);done++;}
    else failed++;
    in_job=0;cleanup();fflush(stdout);}
  printf("\nConverted %d, skipped %d, failed %d.\nOutput folder: %s\n",done,skipped,failed+bad_inputs,output);
  finish(failed+bad_inputs?1:0);return 0;}

#ifdef _WIN32
int wmain(int argc,wchar_t**wargv){
  SetConsoleOutputCP(CP_UTF8);DWORD ids[2];pause_end=GetConsoleProcessList(ids,2)==1;
  char**argv=malloc(argc*sizeof*argv);for(int i=0;i<argc;i++)argv[i]=U(wargv[i]);
  return real_main(argc,argv);}
#else
int main(int argc,char**argv){return real_main(argc,argv);}
#endif
