/* Platform layer: every string is UTF-8. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#define SEP "\\"
#define EXE ".exe"
static wchar_t *W(const char *s){int n=MultiByteToWideChar(CP_UTF8,0,s,-1,0,0);wchar_t*w=malloc(n*2);MultiByteToWideChar(CP_UTF8,0,s,-1,w,n);return w;}
static char *U(const wchar_t *w){int n=WideCharToMultiByte(CP_UTF8,0,w,-1,0,0,0,0);char*s=malloc(n);WideCharToMultiByte(CP_UTF8,0,w,-1,s,n,0,0);return s;}
static FILE *ufopen(const char*p,const char*m){return _wfopen(W(p),W(m));}
static void remove_u(const char*p){DeleteFileW(W(p));}
static int exists(const char*p){return GetFileAttributesW(W(p))!=INVALID_FILE_ATTRIBUTES;}
static void mkdir_u(const char*p){CreateDirectoryW(W(p),0);}
static char *fullpath(const char*p){static wchar_t b[4096];GetFullPathNameW(W(p),4096,b,0);return U(b);}
static char *exe_dir(void){static wchar_t b[4096];GetModuleFileNameW(0,b,4096);char*s=U(b);*strrchr(s,'\\')=0;return s;}
static char *make_tmp(void){static wchar_t b[MAX_PATH];GetTempPathW(MAX_PATH,b);char*t=U(b),*r=malloc(strlen(t)+64);
  sprintf(r,"%ssit2chd-%lu-%lu",t,GetCurrentProcessId(),GetTickCount());if(!CreateDirectoryW(W(r),0))return 0;return r;}
/* first regular file below dir; with del!=0 remove everything instead */
static char *walk(const char*dir,int del){
  char pat[4096];WIN32_FIND_DATAW d;char*hit=0;snprintf(pat,sizeof pat,"%s\\*",dir);
  HANDLE h=FindFirstFileW(W(pat),&d);if(h==INVALID_HANDLE_VALUE)return 0;
  do{ if(!wcscmp(d.cFileName,L".")||!wcscmp(d.cFileName,L".."))continue;
    char*p=malloc(4096);snprintf(p,4096,"%s\\%s",dir,U(d.cFileName));
    if(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY){char*r=walk(p,del);if(r)hit=r;}
    else if(del)DeleteFileW(W(p)); else hit=p;
  }while((del||!hit)&&FindNextFileW(h,&d));
  FindClose(h);if(del)RemoveDirectoryW(W(dir));return hit;}
/* run argv; stdout goes to outfile when given */
static int run(char**argv,const char*outfile){
  static wchar_t cl[32768];int n=0;
  for(int i=0;argv[i];i++){wchar_t*a=W(argv[i]);int bs=0;if(i)cl[n++]=L' ';cl[n++]=L'"';
    for(;*a&&n<32000;a++){if(*a==L'\\')bs++;else{if(*a==L'"'){for(int k=0;k<=bs;k++)cl[n++]=L'\\';}bs=0;}cl[n++]=*a;}
    while(bs--)cl[n++]=L'\\';cl[n++]=L'"';}
  cl[n]=0;
  STARTUPINFOW si={sizeof si};PROCESS_INFORMATION pi;HANDLE f=INVALID_HANDLE_VALUE;BOOL inh=FALSE;
  if(outfile){SECURITY_ATTRIBUTES sa={sizeof sa,0,TRUE};f=CreateFileW(W(outfile),GENERIC_WRITE,0,&sa,CREATE_ALWAYS,0,0);
    si.dwFlags=STARTF_USESTDHANDLES;si.hStdOutput=f;si.hStdError=GetStdHandle(STD_ERROR_HANDLE);si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);inh=TRUE;}
  if(!CreateProcessW(0,cl,0,0,inh,0,0,0,&si,&pi))return -1;
  WaitForSingleObject(pi.hProcess,INFINITE);DWORD rc=1;GetExitCodeProcess(pi.hProcess,&rc);
  CloseHandle(pi.hProcess);CloseHandle(pi.hThread);if(outfile)CloseHandle(f);return (int)rc;}
#else
#include <unistd.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#define SEP "/"
#define EXE ""
static FILE *ufopen(const char*p,const char*m){return fopen(p,m);}
static void remove_u(const char*p){unlink(p);}
static int exists(const char*p){return !access(p,F_OK);}
static void mkdir_u(const char*p){mkdir(p,0700);}
static char *fullpath(const char*p){if(*p=='/')return strdup(p);char c[4096],*r=malloc(8192);if(!getcwd(c,sizeof c))exit(1);sprintf(r,"%s/%s",c,p);return r;}
static char *exe_dir(void){static char b[4096];ssize_t n=readlink("/proc/self/exe",b,4095);b[n>0?n:0]=0;*strrchr(b,'/')=0;return b;}
static char *make_tmp(void){char*t=strdup("/tmp/sit2chd-XXXXXX");return mkdtemp(t);}
static char *walk(const char*dir,int del){
  DIR*d=opendir(dir);if(!d)return 0;struct dirent*e;char*hit=0;
  while((del||!hit)&&(e=readdir(d))){if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;
    char*p=malloc(4096);snprintf(p,4096,"%s/%s",dir,e->d_name);struct stat s;lstat(p,&s);
    if(S_ISDIR(s.st_mode)){char*r=walk(p,del);if(r)hit=r;}else if(del)unlink(p);else hit=p;}
  closedir(d);if(del)rmdir(dir);return hit;}
static int run(char**argv,const char*outfile){
  pid_t p=fork();if(!p){if(outfile){int f=open(outfile,O_WRONLY|O_CREAT|O_TRUNC,0600);dup2(f,1);}execvp(argv[0],argv);_exit(127);}
  int s;waitpid(p,&s,0);return WIFEXITED(s)?WEXITSTATUS(s):1;}
#endif
/* first file called name in dir, then in its subfolders */
static char *find_file(const char*dir,const char*name,int depth){
  char*p=malloc(8192);snprintf(p,8192,"%s" SEP "%s",dir,name);if(exists(p))return p;
  if(depth>6)return 0;
#ifdef _WIN32
  WIN32_FIND_DATAW d;snprintf(p,8192,"%s\\*",dir);HANDLE h=FindFirstFileW(W(p),&d);if(h==INVALID_HANDLE_VALUE)return 0;char*hit=0;
  do{if(!(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(d.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||!wcscmp(d.cFileName,L".")||!wcscmp(d.cFileName,L".."))continue;
    snprintf(p,8192,"%s\\%s",dir,U(d.cFileName));hit=find_file(p,name,depth+1);
  }while(!hit&&FindNextFileW(h,&d));FindClose(h);return hit;
#else
  DIR*d=opendir(dir);if(!d)return 0;struct dirent*e;char*hit=0;
  while(!hit&&(e=readdir(d))){if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;
    snprintf(p,8192,"%s/%s",dir,e->d_name);struct stat s;if(!lstat(p,&s)&&S_ISDIR(s.st_mode))hit=find_file(p,name,depth+1);}
  closedir(d);return hit;
#endif
}
/* call cb for every regular file directly inside dir; returns 0 if dir is not a folder */
static int list_dir(const char*dir,void(*cb)(char*)){
#ifdef _WIN32
  DWORD a=GetFileAttributesW(W(dir));if(a==INVALID_FILE_ATTRIBUTES||!(a&FILE_ATTRIBUTE_DIRECTORY))return 0;
  char*p=malloc(8192);snprintf(p,8192,"%s\\*",dir);WIN32_FIND_DATAW d;HANDLE h=FindFirstFileW(W(p),&d);if(h==INVALID_HANDLE_VALUE)return 1;
  do{if(!(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)){char*f=malloc(8192);snprintf(f,8192,"%s\\%s",dir,U(d.cFileName));cb(f);}}while(FindNextFileW(h,&d));
  FindClose(h);
#else
  DIR*d=opendir(dir);if(!d)return 0;struct dirent*e;
  while((e=readdir(d))){char*f=malloc(8192);snprintf(f,8192,"%s/%s",dir,e->d_name);struct stat s;if(!stat(f,&s)&&S_ISREG(s.st_mode))cb(f);}
  closedir(d);
#endif
  return 1;}
