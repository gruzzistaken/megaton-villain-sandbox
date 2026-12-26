/* Checks villain_sandbox.c against the real game file: its code is copied to
 * a free address (as Windows does), and the functions that work without a running
 * game are called for real. */
#include "villain_sandbox.c"
static int fails; static char shown[4096]; static BYTE keys_down[256], keys_new[256], hid[256]; static int blocked;
#define CHECK(c) do{ if(!(c)){printf("FAILED line %d: %s\n",__LINE__,#c);fails++;} }while(0)
static void t_log(const char*f,...){va_list a;va_start(a,f);printf("  log: ");vprintf(f,a);puts("");va_end(a);}
static void t_frame(void(*f)(void)){(void)f;} static int t_held(int k){return keys_down[k];} static int t_new(int k){return keys_new[k];}
static void t_block(int on){blocked=on;} static void t_text(const char*s){snprintf(shown,sizeof shown,"%s",s?s:"");} static void t_hide(int k,int on){hid[k]=on;}
static float flashed; static void t_flash(float a){ flashed=a; }
static List *lk_types; static DWORD lk_rest;
static char __attribute__((thiscall)) fake_look(BYTE *a,const float *b,List *t,void *f,DWORD h,DWORD l){lk_types=t;lk_rest=(DWORD)a+(DWORD)b+(DWORD)f+h+l;return 5;}
static unsigned vr_pad; static int vr_off; static unsigned t_vr(void){return vr_pad;} static void t_vr_block(int on){vr_off=on;}
static int pics[5],pic_w[5],pic_h[5],pic_draws; static unsigned pic[5][700000]; static float pic_size[5]; static void t_picture(int c,const unsigned*p,int w,int h,float s){ pics[c]=p!=NULL; pic_draws++; if(p&&w*h<=700000){ memcpy(pic[c],p,w*h*4); pic_w[c]=w; pic_h[c]=h; pic_size[c]=s; } }
static const MegaApi t_api={5,t_log,t_frame,t_held,t_new,t_block,t_text,t_hide,t_flash,t_vr,t_vr_block,t_picture};
static void frame(void);
static void tap(int k){keys_down[k]=keys_new[k]=1;last_update=GetTickCount();frame();keys_new[k]=0;keys_down[k]=0;last_update=GetTickCount();frame();}
static int map_game(const char*path){ FILE*f=fopen(path,"rb"); static BYTE file[8000000]; size_t n=fread(file,1,sizeof file,f); IMAGE_NT_HEADERS*nt=(void*)(file+((IMAGE_DOS_HEADER*)file)->e_lfanew); IMAGE_SECTION_HEADER*s=IMAGE_FIRST_SECTION(nt); int i;
  BYTE*m=VirtualAlloc(NULL,nt->OptionalHeader.SizeOfImage,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE); IMAGE_IMPORT_DESCRIPTOR*d; fclose(f); if(!n||!m)return 0;
  memcpy(m,file,nt->OptionalHeader.SizeOfHeaders); for(i=0;i<nt->FileHeader.NumberOfSections;i++)memcpy(m+s[i].VirtualAddress,file+s[i].PointerToRawData,s[i].SizeOfRawData<s[i].Misc.VirtualSize?s[i].SizeOfRawData:s[i].Misc.VirtualSize);
  base=m; { BYTE*q=m+nt->OptionalHeader.DataDirectory[5].VirtualAddress,*e=q+nt->OptionalHeader.DataDirectory[5].Size; DWORD by=(DWORD)m-0x400000; /* move the addresses inside the code, as Windows does */
    while(q<e&&((DWORD*)q)[1]){ DWORD page=((DWORD*)q)[0],size=((DWORD*)q)[1],k; WORD*w=(WORD*)(q+8); for(k=0;k<(size-8)/2;k++)if(w[k]>>12==3)*(DWORD*)(m+page+(w[k]&0xfff))+=by; q+=size; } }
  for(d=(void*)(m+nt->OptionalHeader.DataDirectory[1].VirtualAddress);d->Name;d++){ HMODULE h; IMAGE_THUNK_DATA*a=(void*)(m+d->OriginalFirstThunk),*b=(void*)(m+d->FirstThunk); char*nm=(char*)m+d->Name; if(_stricmp(nm,"MSVCR100.dll")&&_stricmp(nm,"MSVCP100.dll")&&_stricmp(nm,"KERNEL32.dll"))continue; h=LoadLibraryA(nm); if(!h){printf("no %s\n",nm);return 0;}
    for(;a->u1.AddressOfData;a++,b++)if(!IMAGE_SNAP_BY_ORDINAL(a->u1.Ordinal))b->u1.Function=(DWORD)GetProcAddress(h,((IMAGE_IMPORT_BY_NAME*)(m+a->u1.AddressOfData))->Name);} return 1; }
static BYTE outer[0x1000],inner[0x1000],subs[0x400],game_app[0x2000]; static List lists_o[200],*tab_o[200],lists_i[200],*tab_i[200];
static BYTE ufo_mem[3][0x700],*ufos_o[1],*ufos_i[2],*sub_items[1];
static int built; static int __attribute__((thiscall)) fake_menu(void*self,int a){ built=self==(void*)0x1234&&a==77&&GLOBAL(BYTE,FREE_UNLOCKED)==1; return 42; }
static const char*gone=""; static int fake_gone(const char*n){ return !strcmp(n,gone); }
static BYTE place_mem[3][0x100],*kids[4]; static float put[3]; static BYTE*seen_scene;
static int sm_made,sm_cleared,sm_cuts; static unsigned sm_number; static float sm_at[3],sm_size; static BYTE*sm_obs;
static int fake_buildings(const float*b,unsigned*f,int most){ (void)b; CHECK(most>0); f[0]=sm_number; return sm_number>0; }
static BYTE*fake_smoke(const float*at,float size){ BYTE*o=sm_obs+0x200*sm_made++; memcpy(sm_at,at,12); sm_size=size; memcpy(o+0x60,at,12); return o; }
static void fake_clear(BYTE*o){ CHECK(o!=NULL); sm_cleared++; }
static char __cdecl fake_cut(const float*b,float*s,int f){ (void)b; (void)s; (void)f; return sm_cuts; }
static BYTE sl_model[0x40]; static int __cdecl fake_slice(const float*p,BYTE**a,void*m,BYTE**b,int f){ (void)p; CHECK(m==(void*)5&&f==1); *(int*)(sl_model+0x20)=sm_cuts; *a=sl_model; *b=NULL; return 77; }
static int tc_hit; static float tc_up; static int __cdecl fake_touch(Touch t){ float*w=(float*)t.v[1]; CHECK(t.v[11]==77); if(!tc_hit) return 0x1200; if(tc_up){ w[1]=tc_up; return 0x3401; } w[0]=-5; w[2]=4; return 0x3401; }
static int fl_blasts; static float fl_at[3]; static void fl_play(const char*n,const float*at,float size,unsigned p,unsigned skip){ CHECK(!strcmp(n,BUILDING_BLAST)&&size==BLAST_SIZE&&!p&&!skip); memcpy(fl_at,at,12); fl_blasts++; }
static float fl_line[7]; static int fl_breaks,fl_looks; static void fake_line(const float*l){ memcpy(fl_line,l,sizeof fl_line); fl_breaks++; }
static int fl_buildings(const float*b,unsigned*f,int most){ (void)most; fl_looks++; f[0]=3; return b[0]+b[3]>1000&&b[0]-b[3]<1030; }
static int thin_building(const float*b,unsigned*f,int most){ float y=b[1]; (void)most; f[0]=12; return y-b[3]<41&&fabs(b[0]-88)<b[3]&&fabs(b[2]-91)<b[3]; }
static BYTE wd_part[2][0x200],wd_copy[SMOKE_KINDS][0x200]; static float wd_points[2+SMOKE_KINDS][8][24]; static int wd_copies,wd_ready;
static void wd_fill(BYTE*p,float(*pts)[24]){ static const int at[6]={PART_RADIUS,PART_LIFE,PART_OFTEN,PART_ALPHA,PART_SIZE,PART_COLOUR}; int i; for(i=0;i<6;i++){ int c=i==5; *(float**)(p+at[i]+(c?16:8))=pts[i]; *(int*)(p+at[i]+(c?20:12))=i==3?4:i>3?2:1; } }
static int yes_hands(void){ return 1; }
static int kicks; static void count_kick(void*p,const float*v){ (void)p; (void)v; kicks++; }
static BYTE*wd_get(const char*e,int n,int p,BYTE*k){ CHECK(!strcmp(e,SMOKE)&&n==2&&k==BITS); return wd_part[p]; }
static BYTE*wd_do_copy(BYTE*p){ BYTE*c=wd_copy[wd_copies]; CHECK(p==wd_part[1]&&wd_copies<SMOKE_KINDS); memcpy(c,p,0x200); memcpy(wd_points[2+wd_copies],wd_points[1],sizeof wd_points[1]); wd_fill(c,wd_points[2+wd_copies]); wd_copies++; return c; }
static void wd_do_ready(BYTE*p){ (void)p; wd_ready++; }
static int home_ok; static BYTE*fake_place(const char*n,const char*p,float*w,float d){ BYTE*q=place_mem[2]; if(!strcmp(n,"go_nowhere")){ CHECK(!strcmp(p,"universe")&&GLOBAL(BYTE*,CURRENT_SCENE)==outer); return NULL; } if(!strcmp(n,"go_home")){ CHECK(!strcmp(p,"universe")&&GLOBAL(BYTE*,CURRENT_SCENE)==outer&&fabs(w[0]+.68)<.001); if(!home_ok) return NULL; } else CHECK(!strcmp(p,!strncmp(n,"go_galaxy_",10)?"universe":strncmp(n,"go_",3)?"earth":n+3)&&d==0); *(const char**)(q+8)=strdup(n); memcpy(put,w,12); seen_scene=GLOBAL(BYTE*,CURRENT_SCENE); kids[1]=q; *(int*)(place_mem[0]+0x78)=2; return q; }
static int runs,deep=1; static char order[64]; static void fake_run(const char*s){ if(strlen(order)<60)strcat(order,strstr(s,"CloseUfoGroup")?"|":strstr(s,"SpawnObject")?"S":"."); if(++runs<50){ do_jobs(); if(deep)do_jobs_once(); } }
static int blasts,shot_ends; static float blast_at[3]; static void fake_blast(const float*a,const float*w){ blasts++; memcpy(blast_at,a,12); CHECK(w[1]==-1); }
static BYTE parts_mem[3][0x200],points_mem[10][64]; static BYTE*fake_part(const char*e,int n,int p,BYTE*k){ (void)n; (void)k; return !strcmp(e,WAKE)?parts_mem[2]:p==1?parts_mem[0]:parts_mem[1]; }
static int plays; static float play_at[200][3],play_size[200]; static void fake_play(const char*e,const float*at,float size,unsigned n,unsigned skip){ CHECK(!strcmp(e,ERUPTION)&&n==3&&(skip==5||(skip==6&&ruin.going))&&plays<200); memcpy(play_at[plays],at,12); play_size[plays++]=size; }
static int steps; static void fake_in(BYTE*a,BYTE*b){ (void)a; CHECK(b==outer||b==inner); steps++; } static void fake_out(BYTE*a){ (void)a; steps--; }
static int builds; static void fake_build(BYTE*scene,BYTE*p){ CHECK(scene&&p&&!(p[0x1c]&8)); builds++; }
static int far_breaks; static int fake_break(BYTE*p){ (void)p; far_breaks++; return 1; }
static void __thiscall fake_shot(BYTE*s,float d){ float*a=(float*)(s+SHOT_AT),*w=(float*)(s+SHOT_WAY); int i; for(i=0;i<3;i++)a[i]+=w[i]*25000*d; *(float*)(s+SHOT_GONE)+=25000*d; if(shot_ends&&a[1]<=0){ s[SHOT_LANDED]=1; if(shot_ends==2)*(float*)(subs+BLAST_ENDS)=*(float*)(game_app+GAME_TIME)+21.5f; } }
static void fire(BYTE*s,int n,float held,float y){ float*w=(float*)(s+SHOT_WAY); memset(s,0,0x280); *(int*)(s+SHOT_KIND)=1; *(int*)(s+SHOT_NUMBER)=n; *(float*)(s+SHOT_AT+4)=4557; w[0]=.6f; w[1]=y; *(float*)(s+SHOT_SPEED)=25000; *(float*)(s+SHOT_RANGE)=50000; charge=held; for(n=0;n<200&&!s[SHOT_LANDED]&&!(s[0x1c]&8);n++)my_shot_update(s,NULL,1/60.f); }
static void ready_shot(BYTE*s,int n,float y){ float*w=(float*)(s+SHOT_WAY); memset(s,0,0x280); *(int*)(s+SHOT_KIND)=1; *(int*)(s+SHOT_NUMBER)=n; *(float*)(s+SHOT_AT+4)=4557; w[0]=.6f; w[1]=y; *(float*)(s+SHOT_SPEED)=25000; *(float*)(s+SHOT_RANGE)=50000; }
static void __thiscall fake_player(BYTE*p,float d){ (void)p;(void)d; }
static int shot_sets, shot_news; static BYTE shots3[9][0x280], cam3[0x300]; static float shot_ats[9][3];
static void t_set_up(BYTE*s,const float*at,const float*way,void*owner,int kind,float size) { CHECK((owner==cam3||owner==GLOBAL(void*,PLAYER))&&size==.05f&&(kind>=0&&kind<=2)&&shot_sets<9); memcpy(shot_ats[shot_sets],at,12); memcpy(s+SHOT_WAY,way,12); make_unit((float*)(s+SHOT_WAY)); shot_sets++; }
static BYTE*t_new_shot(void) { return shots3[++shot_news]; }
static void fire3(int kind,const float*way) { static const float at[3]={1,2,3}; shot_sets=shot_news=0; ((SetUpFn)(void*)(AT(BLAST_FIRES)+5+*(int*)AT(BLAST_FIRES+1)))(shots3[0],at,way,cam3,kind,.05f); }
static void test_blast(void)
{
  static const float ways[][3]={{0,0,1},{3,4,0},{0,-1,0},{.1f,.99f,.1f},{-1,-1,-1}}; int i,c,n,g,k,j; BYTE mode=GLOBAL(BYTE,FREE_MODE); BYTE*camera=GLOBAL(BYTE*,CAMERA);
  CHECK(connect_blast()); CHECK(*(int*)AT(KICKS+1)==(int)((BYTE*)my_kick-AT(KICKS+5))); CHECK(!connect_blast()); do_set_up_shot=t_set_up; do_new_shot=t_new_shot; GLOBAL(BYTE,FREE_MODE)=1;
  *(float*)(cam3+0x1d0)=.6f; *(float*)(cam3+0x1d8)=.8f;
  for(n=0;n<COUNT(shot_counts);n++) for(g=0;g<COUNT(spreads);g++) for(c=0;c<2;c++) for(i=0;i<5;i++) {
    int want=shot_counts[n]; float mid[3],side[3],angles[9]; shots=n; spread=g; GLOBAL(BYTE*,CAMERA)=c?cam3:NULL;
    fire3(0,ways[i]); CHECK(shot_sets==want&&shot_news==want-1);
    memcpy(mid,ways[i],12); make_unit(mid); sideways(mid,side);
    for(k=0;k<want;k++) { float*w=(float*)(shots3[k]+SHOT_WAY); float a=atan2f(dot(w,side),dot(w,mid))*57.29578f; CHECK(!memcmp(shot_ats[k],shot_ats[0],12)); for(j=k;j>0&&angles[j-1]>a;j--) angles[j]=angles[j-1]; angles[j]=a; }
    for(k=0;k<want;k++) CHECK(fabsf(angles[k]-(k-(want-1)/2.f)*spreads[g])<.05f);      /* evenly spaced, the same on both sides */
  }
  /* megatons: several, but one when it can break a planet by the mod's count or the game's */
  { float held=3; shots=2; spread=3; megaton_held=&held; charge=3; memset(extra_megatons,0,sizeof extra_megatons); for(i=0;i<3;i++) { *(int*)(shots3[i]+SHOT_NUMBER)=70+i; shots3[i][SHOT_BREAKER]=1; }
    fire3(1,ways[0]); CHECK(shot_sets==3&&!is_extra(70)&&is_extra(71)&&is_extra(72)&&shots3[0][SHOT_BREAKER]==1&&!shots3[1][SHOT_BREAKER]&&!shots3[2][SHOT_BREAKER]);
    charge=31; fire3(1,ways[0]); CHECK(shot_sets==1); charge=3; held=31; fire3(1,ways[0]); CHECK(shot_sets==1); held=3; fire3(2,ways[0]); CHECK(shot_sets==1); megaton_held=NULL; charge=0; memset(extra_megatons,0,sizeof extra_megatons); }
  CHECK((BYTE*)my_megaton_set_up==AT(MEGATON_FIRES)+5+*(int*)AT(MEGATON_FIRES+1));
  GLOBAL(BYTE,FREE_MODE)=0; fire3(0,ways[0]); CHECK(shot_sets==1);
  shots=0; spread=3; GLOBAL(BYTE,FREE_MODE)=mode; GLOBAL(BYTE*,CAMERA)=camera;
}
/* The same for the megaton's ball. */
BYTE ball_player[0x1000]; static float ball_ways[20][3]; static int ball_runs, ball_dirty; int ball_flag; float ball_zero[4];
__attribute__((cdecl,force_align_arg_pointer)) void t_ball(BYTE*p,int*frame) { memcpy(ball_ways[ball_runs],p+BALL_WAY,12); if(frame[3]!=0x1234) ball_dirty++; frame[3]=ball_runs; ball_runs++; }
__attribute__((naked)) void t_ball_go(void) { __asm__("sete _ball_flag\n\tmovl %esp,%eax\n\tpushl %eax\n\tpushl %esi\n\tcall _t_ball\n\taddl $8,%esp\n\tjmp _my_ball_out"); }
__attribute__((naked)) void t_ball_end(void) { __asm__("movups %xmm0,_ball_zero\n\tmovl %ebp,%esp\n\tpopl %edi\n\tpopl %esi\n\tpopl %ebx\n\tpopl %ebp\n\tret"); }
__attribute__((naked)) void t_ball_run(void) { __asm__("pushl %ebp\n\tpushl %ebx\n\tpushl %esi\n\tpushl %edi\n\tmovl %esp,%ebp\n\tsubl $0x330,%esp\n\tmovl $0x1234,12(%esp)\n\tmovl $_ball_player,%esi\n\tjmp _my_ball_in"); }
static void test_balls(void)
{
  int n,k,j,want; BYTE mode=GLOBAL(BYTE,FREE_MODE),*was=GLOBAL(BYTE*,PLAYER),*camera=GLOBAL(BYTE*,CAMERA); void*go,*end; float way[3]={0,0,1},side[3];
  CHECK(connect_balls()); CHECK(!connect_balls()); CHECK(ball_go==AT(0x5418d4)&&ball_end==AT(0x541d4a)); CHECK(*AT(BALL_IN)==0xe9&&*AT(BALL_OUT)==0xe9&&AT(BALL_IN)+5+*(int*)AT(BALL_IN+1)==(BYTE*)my_ball_in&&AT(BALL_OUT)+5+*(int*)AT(BALL_OUT+1)==(BYTE*)my_ball_out);
  go=ball_go; end=ball_end; ball_go=t_ball_go; ball_end=t_ball_end; do_set_up_shot=t_set_up; do_new_shot=t_new_shot; GLOBAL(BYTE,FREE_MODE)=1; GLOBAL(BYTE*,PLAYER)=ball_player; GLOBAL(BYTE*,CAMERA)=NULL; spread=4; charge=3; sideways(way,side); memcpy(ball_player+BALL_WAY,way,12);
  for(n=0;n<COUNT(shot_counts);n++) {
    want=shot_counts[n]; shots=n; fire3(1,way); CHECK(shot_sets==want);
    for(k=0;k<2;k++) { ball_runs=ball_dirty=0; ball_zero[0]=5; *(int*)(ball_player+0xe0)=k; t_ball_run(); CHECK(ball_runs==want&&!ball_dirty&&ball_flag==!k&&ball_zero[0]==0&&ball.running==-1&&!memcmp(ball_player+BALL_WAY,way,12)); }
    if(want>1) for(k=0;k<want;k++) { int hits=0; for(j=0;j<want;j++) hits+=!memcmp(ball_ways[j],shots3[k]+SHOT_WAY,12); CHECK(hits==1); }      /* one ball along each megaton */
  }
  fire3(0,way); ball_runs=0; t_ball_run(); CHECK(ball_runs==9);                         /* a simple blast changes nothing for them */
  GLOBAL(BYTE,FREE_MODE)=0; ball_runs=0; t_ball_run(); CHECK(ball_runs==1); GLOBAL(BYTE,FREE_MODE)=1;
  charge=31; fire3(1,way); ball_runs=0; t_ball_run(); CHECK(ball_runs==1);              /* a planet breaker is one */
  shots=0; spread=3; charge=0; memset(extra_megatons,0,sizeof extra_megatons); ball_go=go; ball_end=end; GLOBAL(BYTE,FREE_MODE)=mode; GLOBAL(BYTE*,PLAYER)=was; GLOBAL(BYTE*,CAMERA)=camera;
}
/* A stand-in for the game's heat ray code: my_beam_in, a block that notes what it sees and scribbles over its frame, my_beam_out. */
static BYTE ray_obj[20][0x40]; BYTE ray_player[0x1000]; static float ray_ways[20][3]; static int ray_runs, ray_seen[20], ray_dirty; int ray_flag;
__attribute__((cdecl,force_align_arg_pointer)) void t_ray(BYTE*p,int*frame) { memcpy(ray_ways[ray_runs],p+BEAM_WAY,12); ray_seen[ray_runs]=*(int*)(p+0x914); (*(int*)(p+0x914))++; *(int*)(p+TRAIL_ON)=(int)ray_obj[ray_runs]; *(int*)(ray_obj[ray_runs]+0x14)=14; *(int*)(p+0x968)=1; ((float*)(p+0x97c))[0]=ray_runs; *(float*)(p+BEAM_TIMES)+=1; if(frame[3]!=0x1234) ray_dirty++; frame[3]=ray_runs; ray_runs++; }
__attribute__((naked)) void t_ray_go(void) { __asm__("movl %esp,%eax\n\tpushl %eax\n\tpushl %ebx\n\tcall _t_ray\n\taddl $8,%esp\n\tjmp _my_beam_out"); }
__attribute__((naked)) void t_ray_end(void) { __asm__("sete _ray_flag\n\tmovl %ebp,%esp\n\tpopl %edi\n\tpopl %esi\n\tpopl %ebx\n\tpopl %ebp\n\tret"); }
__attribute__((naked)) void t_ray_run(void) { __asm__("pushl %ebp\n\tpushl %ebx\n\tpushl %esi\n\tpushl %edi\n\tmovl %esp,%ebp\n\tsubl $0x120,%esp\n\tmovl $0x1234,12(%esp)\n\tmovl $_ray_player,%ebx\n\tjmp _my_beam_in"); }
static int ray_draws; static float ray_ends[20][3]; static void __thiscall t_draw(void*l,const float*from,const float*to,float w,void*look,void*c,int a,float b) { CHECK(l==(void*)5&&w==2&&look==(void*)6&&c==(void*)7&&a==8&&b==9&&from==ray_ends[19]); memcpy(ray_ends[ray_draws++],to,12); }
static int tr_draws,tr_glows; static BYTE*tr_points[20]; static void t_trail(int o,BYTE*p,BYTE*w){ CHECK(w==p+12); CHECK(o>=(int)ray_obj[0]&&o<(int)ray_obj[20]); tr_points[tr_draws++]=p; }
static void t_glow(const float*at,const float*c,float size){ (void)at; CHECK(size==.5f?fabsf(c[0]-1)<.01f&&fabsf(c[1]-128/255.f)<.01f&&c[2]==0:size==.25f&&c[2]==1); tr_glows++; }
int tr_eax,tr_ok; __attribute__((naked)) void t_trail_end(void){ __asm__("movl %eax,_tr_eax\n\tfaddp\n\tfistpl _tr_ok\n\tmovd %xmm1,%eax\n\taddl %eax,_tr_ok\n\tpopl %esi\n\tret"); }
__attribute__((naked)) void t_trail_run(void){ __asm__("pushl %esi\n\tmovl $_ray_player,%esi\n\tfld1\n\tfld1\n\tmovl $40,%eax\n\tmovd %eax,%xmm1\n\tjmp _my_trails"); }
static void test_beams(void)
{
  static BYTE*ray_list[20]; static BYTE*ray_scene[0x40]; static List ray_objs,*ray_tab[200]; BYTE*scene_was=GLOBAL(BYTE*,CURRENT_SCENE); void*tgo;
  int n,f,k,want; BYTE mode=GLOBAL(BYTE,FREE_MODE),*was=GLOBAL(BYTE*,PLAYER); void*go,*end; float way[3]={0,0,1},side[3],m[3]; DrawBeamFn draw;
  CHECK(connect_beams()); CHECK(!connect_beams()); CHECK(beam_go==AT(0x5c351a)&&beam_end==AT(0x5c44af)); CHECK(*AT(BEAM_IN)==0xe9&&*AT(BEAM_OUT)==0xe9&&*AT(TRAIL_IN)==0xe9&&trail_go==AT(0x541575)&&*AT(0x541575)==0xf3); tgo=trail_go; trail_go=t_trail_end; do_draw_trail=t_trail; do_ray_glow=t_glow; for(k=0;k<20;k++) ray_list[k]=ray_obj[k]; ray_objs.items=ray_list; ray_objs.count=20; ray_tab[14]=&ray_objs; *(List***)((BYTE*)ray_scene+0x1c)=ray_tab; GLOBAL(BYTE*,CURRENT_SCENE)=(BYTE*)ray_scene;
  draw=(DrawBeamFn)(AT(0x54133b)+5+*(int*)AT(0x54133c)); CHECK((void*)draw==(void*)my_draw_beam); go=beam_go; end=beam_end; beam_go=t_ray_go; beam_end=t_ray_end; do_draw_beam=t_draw; GLOBAL(BYTE,FREE_MODE)=1; GLOBAL(BYTE*,PLAYER)=ray_player; spread=4; sideways(way,side);
  for(n=0;n<COUNT(shot_counts);n++) {
    want=shot_counts[n]; shots=n; memset(ray_player,0,sizeof ray_player); memcpy(ray_player+BEAM_WAY,way,12);
    ray_runs=0; t_ray_run(); CHECK(ray_runs==1&&ray_flag==1);                          /* off: just the game's own run */
    memset(ray_player+TRAIL,0,0xa8); *(float*)(ray_player+BEAM_ON)=1; *(float*)(ray_player+BEAM_TIMES)=0;
    for(f=0;f<3;f++) {
      ray_runs=ray_dirty=0; ray_player[0x6b4]=f&1; t_ray_run(); CHECK(ray_runs==want&&!ray_dirty&&ray_flag==!(f&1)&&!memcmp(ray_player+BEAM_WAY,way,12)); CHECK(*(float*)(ray_player+BEAM_TIMES)==f+1);
      for(k=0;k<want;k++) CHECK(ray_seen[k]==f);                                       /* each ray has its own memory */
      CHECK(*(int*)(ray_player+TRAIL_ON)==(int)ray_obj[want-1]);
      for(k=0;k<want;k++) { int j,hits=0; float a=(k-(want-1)/2.f)*10; memcpy(m,way,12); for(j=0;j<want;j++) hits+=fabsf(atan2f(dot(ray_ways[j],side),dot(ray_ways[j],m))*57.29578f-a)<.05f; CHECK(hits==1); }
    }
    ray_draws=0; draw((void*)5,ray_ends[19],(float*)(ray_player+BEAM_END),2,(void*)6,(void*)7,8,9); CHECK(ray_draws==want);
    if(want>1) { int sum=0; for(k=0;k<want;k++) sum+=(int)ray_ends[k][0]; CHECK(sum==want*(want-1)/2); }      /* each drawn to its own hit */
    ray_draws=0; draw((void*)5,ray_ends[19],ray_ends[18],2,(void*)6,(void*)7,8,9); CHECK(ray_draws==1);
    beam.color=0xffff8000; tr_draws=tr_glows=0; t_trail_run(); CHECK(tr_draws==want-1&&tr_glows==2*(want-1)&&tr_ok==42&&tr_eax==(int)ray_obj[want-1]); for(k=0;k<tr_draws;k++) CHECK(tr_points[k]==beams[k].trail+0x54);
    ray_objs.count=0; tr_draws=0; t_trail_run(); CHECK(!tr_draws); ray_objs.count=20;                                /* the object is gone */
    *(float*)(ray_player+BEAM_ON)=0; ray_runs=0; t_ray_run(); CHECK(ray_runs==1&&!beam.player); tr_draws=0; t_trail_run(); CHECK(!tr_draws); for(k=0;k<8;k++) CHECK(!*(int*)(beams[k].trail+4)&&!beams[k].on[0]);
  }
  GLOBAL(BYTE,FREE_MODE)=0; *(float*)(ray_player+BEAM_ON)=1; ray_runs=0; t_ray_run(); CHECK(ray_runs==1);
  shots=0; spread=3; beam.player=NULL; beam_go=go; beam_end=end; trail_go=tgo; do_draw_trail=game_draw_trail; do_ray_glow=game_ray_glow; GLOBAL(BYTE*,CURRENT_SCENE)=scene_was; do_draw_beam=(DrawBeamFn)AT(BEAM_DRAW); GLOBAL(BYTE,FREE_MODE)=mode; GLOBAL(BYTE*,PLAYER)=was;
}
static void fake_cool(float t){ (void)t; }
static int placed; static void fake_place_chunk(Chunk*k,const float*m){ CHECK(k->object&&m[15]==1); placed++; }
/* The cutter, on a ball of our own: every chunk is closed, and together they fill the ball. */
static void heap_sum(const Heap*h,double*room,double*open){ unsigned i,n=h->index?h->corners:h->count; int k; for(i=0;i<n;i+=3){ unsigned v[3]; for(k=0;k<3;k++){ v[k]=h->index?h->index[i+k]:i+k; if(v[k]>=h->count){fails++; return;} } const float*a=h->corner[v[0]].at,*b=h->corner[v[1]].at,*c=h->corner[v[2]].at; for(k=0;k<3;k++){ int x=(k+1)%3,y=(k+2)%3; double n=(b[x]-a[x])*(double)(c[y]-a[y])-(b[y]-a[y])*(double)(c[x]-a[x]); open[k]+=n/2; *room+=a[k]*n/6; } for(k=0;k<3;k++){ float f=dot(h->corner[v[k]].face,h->corner[v[k]].face); if(!(f>.9f&&f<1.1f)||!(dot(h->corner[v[k]].at,h->corner[v[k]].at)<4.3f)) fails++; } } }
#define CLOSE_TO(a,b) (fabs((a)-(b))<1e-3)
static void test_cutter(void)
{
    { Heap h={0}; double room=0,open[3]={0}; CHECK(make_core(&h,1)); heap_sum(&h,&room,open); CHECK(room>4.1&&room<4.2&&fabs(open[0])+fabs(open[1])+fabs(open[2])<.01); free(h.corner); }
    { Chunk k={0}; float __attribute__((aligned(16))) one[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},m[16]; k.core=1; k.axis[0]=1; k.way[0]=1; k.speed=.5f; chunk_matrix(&k,5,1,one,m); CHECK(m[0]>1.05f&&m[0]<1.134f&&m[12]==0); chunk_matrix(&k,NOVA_BLAST+.3f,1,one,m); CHECK(CLOSE_TO(m[0],.001f)&&m[12]==0); }
    enum{ROWS=60,COLS=120}; static float at[(ROWS+1)*(COLS+1)*3]; static DWORD facing[(ROWS+1)*(COLS+1)],uv[(ROWS+1)*(COLS+1)]; static unsigned index[ROWS*COLS*6]; Chunkful*into=ahead.into; int left;
    Ball b={at,facing,uv,index,(ROWS+1)*(COLS+1),0,2,{0}}; int r,s,i,k,round; float v; unsigned n;
    for(i=0x420;i<0x7800;i++) if(float_to_half(half_to_float(i))!=(unsigned)i) fails++; CHECK(float_to_half(-1)==0xbc00&&float_to_half(.5f)==0x3800);
    for(r=0;r<=ROWS;r++) for(s=0;s<=COLS;s++){ float a=3.14159265f*r/ROWS,t=6.2831853f*(s%COLS)/COLS,p[3]; n=r*(COLS+1)+s; p[0]=sinf(a)*cosf(t); p[1]=r==0||r==ROWS?cosf(a):cosf(a); p[2]=-sinf(a)*sinf(t); if(r==0||r==ROWS) p[0]=p[2]=0; facing[n]=pack_way(p); for(k=0;k<3;k++) at[n*3+k]=p[k]*2; uv[n]=float_to_half((float)s/COLS)|float_to_half((float)r/ROWS)<<16; }
    for(r=0;r<ROWS;r++) for(s=0;s<COLS;s++){ unsigned a=r*(COLS+1)+s,q[6]={a,a+COLS+1,a+COLS+2,a,a+COLS+2,a+1}; memcpy(index+b.corners,q,sizeof q); b.corners+=6; }
    b.end[0]=b.corners/2/3*3; b.end[1]=b.corners;
    for(round=0;round<4;round++){ double all=0; unsigned corners=0,hot=0; DWORD took=GetTickCount(); srand(round*77+1); if(round){ prepare_cut(); CHECK(ahead.thread!=NULL); if(round==1){ finish_cut(); bend_seed=7; } if(round==3) { finish_cut(); for(n=0;n<b.count*3;n++) at[n]*=.75f; } took=GetTickCount(); } float big=round==3?.421875f:1; left=cut_ball(&b,round==3?1.5f:2); CHECK(left==(round==0?2:round==3?1:0)&&!ahead.ready&&!ahead.thread&&same_ball(&ahead.ball,&b)&&ahead.ball.at!=b.at); took=GetTickCount()-took; v=9;
        CHECK(ahead.plan.first[CHUNKS]>CHUNKS*3/2&&ahead.plan.first[CHUNKS]<=PIECES); for(i=0;i<CHUNKS;i++) CHECK(ahead.plan.first[i+1]>ahead.plan.first[i]&&ahead.plan.first[i+1]-ahead.plan.first[i]<=SPLITS);
        for(i=0;i<ahead.plan.first[CHUNKS];i++){ double room=0,open[3]={0}; heap_sum(&into[i].ground[0],&room,open); heap_sum(&into[i].ground[1],&room,open); heap_sum(&into[i].rock,&room,open); hot+=into[i].hot.count; CHECK(into[i].hot.count<=into[i].rock.count&&into[i].bright.count<=into[i].hot.count);
            if(!(room>.001&&fabs(open[0])+fabs(open[1])+fabs(open[2])<.05)) { printf("chunk %d room %.3f open %.3f %.3f %.3f\n",i,room,open[0],open[1],open[2]); fails++; } all+=room; if(room<v) v=room; corners+=into[i].rock.count+into[i].ground[0].count+into[i].ground[1].count; CHECK(into[i].rock.count+into[i].ground[0].count<65000); }
        printf("cutter: %d pieces, %u ms, room %.2f of %.2f, smallest %.3f, %u corners, %u hot\n",ahead.plan.first[CHUNKS],(unsigned)took,all,4.18879*8,v,corners,hot); CHECK(all<4.18879*8*big&&all>4.18879*8*.9*big&&hot>100&&took<1000); drop_chunkfuls(into,ahead.plan.first[CHUNKS]); }
    /* the split: no jump in place or speed, then the two pieces drift apart */
    { Chunk k[2]; float __attribute__((aligned(16))) one[16]={2,0,0,0,0,2,0,0,0,0,2,0,5,6,7,1},m[16]; float mid[3]={.5f,0,0},at[4][2][3],t[4],d[2]; int j; plan_chunk(&k[0],mid,1,2); CHECK(k[0].split>NOVA_BLAST+1); k[0].axis[0]=k[0].axis[1]=0; k[0].axis[2]=1; k[1]=k[0]; for(i=0;i<2;i++){ k[i].own[0]=.5f; k[i].own[1]=i?.2f:-.2f; k[i].own[2]=0; k[i].leave[0]=k[i].leave[2]=0; k[i].leave[1]=i?.05f:-.05f; k[i].twist=0; }
      t[0]=k[0].split-.01f; t[1]=k[0].split; t[2]=t[1]+.01f; t[3]=t[1]+4; for(j=0;j<4;j++) for(i=0;i<2;i++){ chunk_matrix(&k[i],t[j],1,one,m); for(n=0;n<3;n++) at[j][i][n]=k[i].own[0]*m[n]+k[i].own[1]*m[4+n]+k[i].own[2]*m[8+n]+m[12+n]; }
      for(i=0;i<2;i++) for(n=0;n<3;n++) CHECK(fabsf((at[2][i][n]-at[1][i][n])-(at[1][i][n]-at[0][i][n]))<.0015f);
      for(j=0;j<2;j++){ float v[3]; for(n=0;n<3;n++) v[n]=at[j?3:0][1][n]-at[j?3:0][0][n]; d[j]=sqrtf(dot(v,v)); } CHECK(CLOSE_TO(d[0],.8)&&d[1]>1.5f); }
}

/* the parts of star and gas planet explosions: the shapes, and how they move */
static int props_placed; static void fake_place_prop(BYTE*o,const float*m){ int i; CHECK(o&&m[15]==1); for(i=0;i<16;i++) if(!(fabsf(m[i])<1e5f)) fails++; props_placed++; }
static void test_props(void)
{
    float t,was=1,s,m[16],seen[3]={500,20,30}; Heap h={0},belt[BELTS]={{0}}; unsigned n; int i,k,on=0;
    for(t=0;t<7;t+=1/60.f){ s=belts_size(t); CHECK(s>=0&&s<1.02f&&fabsf(s-was)<.06f); if(t>5.7f) CHECK(s==0); was=s; if(t<5) CHECK(core_size(t)<s); CHECK(core_size(t)<.35f); on+=bolt_is_on(1,t); } CHECK(core_size(7)==0&&on>10&&on<250&&!bolt_is_on(1,5.5f));
    { Prop p={0}; p.size=.5f; p.speed=.5f; was=.4f; for(t=0;t<80;t+=.1f){ s=cloud_size(&p,t); CHECK(s>was); was=s; } CHECK(was<5); } CHECK(left_of(1,2,3)==1&&left_of(4,2,3)==0);
    { float mid[3]={1,2,3},a[3]={1,900,3}; for(k=0;k<2;k++){ face_matrix(k?a:seen,mid,2,m); for(i=0;i<3;i++) CHECK(CLOSE_TO(dot(m+i*4,m+i*4),4)&&fabsf(dot(m+i*4,m+(i+1)%3*4))<1e-3f&&m[12+i]==mid[i]); } CHECK(m[9]>1.99f); }
    bend_seed=5; CHECK(make_cloud(&h,.7f,1,150,.1f,2)&&h.count==150*12); for(n=0;n<h.count;n++) CHECK(h.corner[n].uv[0]>0&&h.corner[n].uv[0]<.125f&&h.corner[n].uv[1]<.25f&&h.corner[n].deep>0); free(h.corner);
    memset(&h,0,sizeof h); CHECK(make_disc(&h,.3f,1,6)&&make_beams(&h)&&make_bolt(&h)); for(n=0;n<h.count;n++) CHECK(dot(h.corner[n].at,h.corner[n].at)<2); free(h.corner);
    { float mid[3]={1.75f,0,0}; double room=0,open[3]={0}; memset(&h,0,sizeof h); CHECK(make_ice(&h,-.2f,.2f,1.25f,2.27f,50,mid)&&h.count==50*24); for(n=0;n<h.count;n+=3){ const float*a=h.corner[n].at,*b=h.corner[n+1].at,*c=h.corner[n+2].at; for(k=0;k<3;k++){ int x=(k+1)%3,y=(k+2)%3; double q=(b[x]-a[x])*(double)(c[y]-a[y])-(b[y]-a[y])*(double)(c[x]-a[x]); open[k]+=q; room+=a[k]*q/6; } } CHECK(room>0&&fabs(open[0])+fabs(open[1])+fabs(open[2])<1e-4); free(h.corner); }
    { double room=0,open[3]={0}; memset(&h,0,sizeof h); CHECK(make_core(&h,1)); roughen(&h); for(n=0;n<h.count;n+=3){ const float*a=h.corner[n].at,*b=h.corner[n+1].at,*c=h.corner[n+2].at; for(k=0;k<3;k++){ int x=(k+1)%3,y=(k+2)%3; double q=(b[x]-a[x])*(double)(c[y]-a[y])-(b[y]-a[y])*(double)(c[x]-a[x]); open[k]+=q; room+=a[k]*q/6; } } CHECK(room>3.5&&room<5&&fabs(open[0])+fabs(open[1])+fabs(open[2])<.01); free(h.corner); }
    /* belts: every triangle of the planet once, and each belt gets some */
    { enum{R=44,S=30}; static float at[(R+1)*(S+1)*3]; static DWORD uv[(R+1)*(S+1)]; static unsigned index[R*S*6]; Ball b={0}; int r,q; b.at=at; b.uv=uv; b.index=index; b.count=(R+1)*(S+1); for(r=0;r<=R;r++) for(q=0;q<=S;q++){ float a=3.14159265f*r/R,z=6.2831853f*q/S; n=r*(S+1)+q; at[n*3]=sinf(a)*cosf(z)*3; at[n*3+1]=cosf(a)*3; at[n*3+2]=-sinf(a)*sinf(z)*3; }
      for(r=0;r<R;r++) for(q=0;q<S;q++){ unsigned a=r*(S+1)+q,z[6]={a,a+S+1,a+S+2,a,a+S+2,a+1}; memcpy(index+b.corners,z,sizeof z); b.corners+=6; } CHECK(make_belts(&b,3,belt)); for(n=0,i=0;i<BELTS;i++){ CHECK(belt[i].count>0); for(k=0;k<(int)belt[i].count;k++) CHECK(dot(belt[i].corner[k].face,belt[i].corner[k].at)>2.99f); n+=belt[i].count; free(belt[i].corner); } CHECK(n==b.corners); }
    /* flying and clearing up, on stand-ins */
    { static BYTE obj[10][0x400]; static BYTE*objs[10]; int oldt=GLOBAL(int,TYPE_PIECE),oldk=GLOBAL(int,TYPE_PLANET); List oldl=lists_o[14],oldpl=lists_o[11]; static BYTE player2[0x1000],pl2[0x400]; static BYTE*pls2[1]={pl2}; BYTE*oldp=GLOBAL(BYTE*,PLAYER);
      GLOBAL(BYTE*,PLAYER)=player2; GLOBAL(int,TYPE_PIECE)=14; GLOBAL(int,TYPE_PLANET)=11; lists_o[11].items=pls2; lists_o[11].count=1; for(i=0;i<10;i++) objs[i]=obj[i]; lists_o[14].items=objs; lists_o[14].count=10; step_in=fake_in; step_out=fake_out; do_place_prop=fake_place_prop;
      memset(&props,0,sizeof props); props.scene=planet_scene(); CHECK(props.scene); props.radius=80; props.now=1; for(i=0;i<16;i+=5) props.matrix[i]=50; props.matrix[15]=1; for(i=0;i<10;i++){ Prop*p=&props.prop[i]; p->object=obj[i]; p->kind=i; p->size=1; p->speed=.3f; p->spin=1; p->end=i==BALL?FOREVER:20; p->base[0]=p->base[4]=p->base[8]=1; } props.count=10;
      run_props(1/60.f); CHECK(props_placed==10); for(n=0;n<60*30;n++) run_props(1/60.f); CHECK(props.count==10&&props.prop[BALL].object&&!props.prop[CLOUD].object&&(obj[CLOUD][0x1c]&8)&&!(obj[BALL][0x1c]&8)&&!steps); clear_props(); CHECK(!props.count&&(obj[BALL][0x1c]&8));
      props.count=1; props.prop[0].object=obj[0]; props.prop[0].end=99; props.time=0; for(n=0;n<9;n++) run_props(1/60.f); CHECK(props.count==1); props.count=1; props.prop[0].object=obj[0]; props.prop[0].end=99; props.time=0; lists_o[14].count=0; run_props(1/60.f); CHECK(!props.count);
      /* what a star leaves outlasts the next explosion, and goes when he travels */
      #define STAR_ do{ memset(&props,0,sizeof props); props.scene=planet_scene(); props.star=props.hole=1; props.radius=80; props.middle[0]=33; for(i=0;i<3;i++){ Prop*p=&props.prop[i]; obj[i][0x1c]&=~8; p->object=obj[i]; p->kind=i==0?BALL:i==1?GLOW:CLOUD; p->size=1; p->end=i<2?FOREVER:200; p->base[0]=p->base[4]=p->base[8]=1; } props.count=3; props.time=AFTER+5; }while(0)
      lists_o[14].count=10; STAR_; put_aside(); CHECK(!props.count&&remains.count==3&&!steps&&!(obj[0][0x1c]&8)&&!(obj[1][0x1c]&8)&&(obj[2][0x1c]&8));
      memset(&props,0,sizeof props); props.scene=planet_scene(); props.radius=5; obj[5][0x1c]&=~8; props.prop[0].object=obj[5]; props.prop[0].end=99; props.count=1; props_placed=0; run_props(1/60.f); run_remains(1/60.f); CHECK(props_placed==3&&props.count==1&&props.radius==5&&remains.count==3&&remains.time>AFTER+5&&remains.middle[0]==33);
      put_aside(); CHECK(!props.count&&(obj[5][0x1c]&8)&&remains.count==3&&!(obj[0][0x1c]&8)); clear_remains(); CHECK(!remains.count&&(obj[0][0x1c]&8)&&(obj[1][0x1c]&8)&&!steps);
      STAR_; props.time=3; put_aside(); CHECK(!remains.count&&!props.count&&(obj[0][0x1c]&8));       /* before it has blown up there's nothing to keep */
      STAR_; put_aside(); lists_o[14].count=0; run_remains(1/60.f); CHECK(!remains.count);
      lists_o[14]=oldl; lists_o[11]=oldpl; GLOBAL(int,TYPE_PIECE)=oldt; GLOBAL(int,TYPE_PLANET)=oldk; GLOBAL(BYTE*,PLAYER)=oldp; do_place_prop=place_object; }
}

static int refreshed; static void fake_refresh(BYTE*p){ (void)p; refreshed++; }
/* the map moves and turns: what's out there keeps its place next to the planets */
static void set_planet(BYTE*p,const float*turn,const float*at,float size){ int i,j; for(i=0;i<3;i++){ for(j=0;j<3;j++) ((float*)(p+0x70))[i*4+j]=turn[i*4+j]*size; ((float*)(p+0xa0))[i]=at[i]; } }
/* cutting a planet in half: the two halves are closed and fill the planet, and the line decides where */
static int splits; static float split_cut[3],split_off; static BYTE*split_planet;
static int fake_split(BYTE*scene,BYTE*p,const float*cut,float off,const float*seen,const float*ring){ (void)seen; (void)ring; CHECK(scene&&steps==1); split_planet=p; splits++; memcpy(split_cut,cut,12); split_off=off; return 1; }
static void test_cut(void)
{
    enum{R=40,S=80}; static float at[(R+1)*(S+1)*3]; static DWORD uv[(R+1)*(S+1)]; static unsigned index[R*S*6]; Ball b={0}; int r,q,k,i,kind,side; unsigned n; float t,was,off,way[3]={.48f,.6f,.64f};
    b.at=at; b.uv=uv; b.index=index; b.count=(R+1)*(S+1); b.parts=2; for(r=0;r<=R;r++) for(q=0;q<=S;q++){ float a=3.14159265f*r/R,z=6.2831853f*(q%S)/S; n=r*(S+1)+q; at[n*3]=(r==0||r==R)?0:sinf(a)*cosf(z)*2; at[n*3+1]=cosf(a)*2; at[n*3+2]=(r==0||r==R)?0:-sinf(a)*sinf(z)*2; }
    for(r=0;r<R;r++) for(q=0;q<S;q++){ unsigned a=r*(S+1)+q,z[6]={a,a+S+1,a+S+2,a,a+S+2,a+1}; memcpy(index+b.corners,z,sizeof z); b.corners+=6; } b.end[0]=b.corners/6*3; b.end[1]=b.corners; bend_seed=3; make_unit(way);
    for(off=-.6f;off<.7f;off+=.3f) for(kind=0;kind<3;kind++){ double all=0; for(side=-1;side<=1;side+=2){ Heap in={0},hot={0},shell[MAX_PARTS]={{0}}; double room=0,open[3]={0},h=1+side*-off,want=3.14159265*h*h*(3-h)/3*8;
        CHECK(make_inside(&in,&hot,2,way,off,side,kind)&&hot.count>0&&hot.count<=in.count); for(n=0;n<in.count;n++){ const Corner*z=&in.corner[n]; CHECK(z->deep>=0&&z->deep<=1&&fabsf(dot(z->at,way)-off*2)<1e-3f&&dot(z->at,z->at)<4.01f&&dot(z->face,way)*side<-.99f); }
        if(kind==2) CHECK(cut_star(2,way,off,side,&shell[0])); else CHECK(cut_shell(&b,way,off*2,side,shell)&&shell[0].count&&shell[1].count);
        for(k=0;k<2;k++){ for(n=0;n<shell[k].count;n++){ CHECK(side*(dot(shell[k].corner[n].at,way)-off*2)>-1e-3f&&dot(shell[k].corner[n].face,shell[k].corner[n].at)>1.9f); } heap_sum(&shell[k],&room,open); } heap_sum(&in,&room,open);
        CHECK(fabs(room-want)<.03*want+.05); CHECK(fabs(open[0])+fabs(open[1])+fabs(open[2])<.15); all+=room; free(in.corner); free(hot.corner); free(shell[0].corner); free(shell[1].corner); } CHECK(all>33&&all<33.6); }
    /* the halves: together at first, then smoothly apart, and the cut sides turn to the player */
    { Prop p[2]; float m[16],one[2][3],mid[3]={5,6,7},eye[3]={5,6,30},before[2][3],faces=0; memset(p,0,sizeof p); memset(&props,0,sizeof props); memcpy(props.middle,mid,12); props.radius=3; props.split=1; for(i=0;i<16;i+=5) props.matrix[i]=3; props.matrix[15]=1; memcpy(props.matrix+12,mid,12);
      for(i=0;i<2;i++){ float to[3]; p[i].kind=HALF; p[i].end=FOREVER; p[i].size=.375f; p[i].way[0]=i?1:-1; for(k=0;k<3;k++) to[k]=eye[k]-mid[k];
        for(k=0;k<3;k++) p[i].base[k]=p[i].way[(k+2)%3]*to[(k+1)%3]-p[i].way[(k+1)%3]*to[(k+2)%3]; make_unit(p[i].base); }
      was=0; for(t=0;t<200;t+=1/30.f){ float gap; for(i=0;i<2;i++){ float c[3]={p[i].way[0]*.375f,0,0}; prop_matrix(&p[i],i,t,eye,m); for(k=0;k<3;k++) one[i][k]=c[0]*m[k]+c[1]*m[4+k]+c[2]*m[8+k]+m[12+k]; if(t>0) CHECK(apart(one[i],before[i])<.05f); memcpy(before[i],one[i],12); faces=-p[i].way[0]*m[2]/3; if(t>10) CHECK(faces>.3f); if(t<.5f) CHECK(fabsf(faces)<.01f); }
        gap=apart(one[0],one[1]); CHECK(gap>=was&&(t>.5f||gap<2.4f)); was=gap; } CHECK(was>6&&was<30); memset(&props,0,sizeof props); }
    /* the line: across cuts, short doesn't, near and dead ones don't, a star keeps its light, the Earth restarts the game */
    { static BYTE pl[0x1000],one[2][0x400]; static BYTE*all[2]={one[0],one[1]}; BYTE*oldp=GLOBAL(BYTE*,PLAYER),*oe=GLOBAL(BYTE*,EARTH); int oldt=GLOBAL(int,TYPE_PLANET),oldr=GLOBAL(int,TYPE_RING),oldn; List ol=lists_o[11],orl=lists_o[12]; float*eye,olde[3]; static const float turn[12]={1,0,0,0,0,1,0,0,0,0,1,0},a0[3]={0,0,0},a1[3]={0,0,400}; float*w=(float*)(pl+BEAM_WAY),*on=(float*)(pl+BEAM_ON); int round; 
      GLOBAL(BYTE*,PLAYER)=pl; GLOBAL(int,TYPE_PLANET)=11; GLOBAL(int,TYPE_RING)=12; lists_o[12].count=0; lists_o[11].items=all; lists_o[11].count=2; eye=(float*)(planet_scene()+0x2e0); memcpy(olde,eye,12); step_in=fake_in; step_out=fake_out; do_play=fake_play; do_split=fake_split; oldn=steps; steps=0; *(BYTE**)(pl+PLAYER_SCENE)=planet_scene(); pl[IN_SPACE]=1; cut_planets=1; breaking_until=0; nova.going=rock.going=ruin.going=0; push.planet[0]=0; dusk.going=0;
      for(round=0;round<9;round++){ float far_=round==3?4.f:20,from=round==1?-.05f:-.5f,to=round==1?.05f:round==8?.4f:.6f; int want=round==0||round==4||round==5||round==8; float*restart=(float*)(subs+RESTART_IN); memset(one,0,sizeof one); lists_o[11].count=2; *(int*)restart=-1; for(i=0;i<2;i++){ *(const char**)(one[i]+8)=i?"behind":"mars"; set_planet(one[i],turn,i?a1:a0,3); *(float*)(one[i]+SIZE)=3; } if(round==2) *(int*)(one[0]+PLANET_KIND)=4; if(round==4) *(int*)(one[0]+PLANET_KIND)=2; if(round==5) GLOBAL(BYTE*,EARTH)=one[0]; if(round==6) cut_planets=0; if(round==7){ cut_planets=1; pl[IN_SPACE]=0; } if(round==8) pl[IN_SPACE]=1;
        eye[0]=eye[1]=0; eye[2]=-far_; memset(&line,0,sizeof line); splits=0; plays=0; for(t=from;t<=to;t+=.02f){ *on=1; w[0]=t*.3f; w[1]=.02f; w[2]=1; if(round==8) w[0]=(t<-.25f?-.5f:t)*.3f; watch_cut(pl,1/60.f); } *on=0; for(i=0;i<3;i++) watch_cut(pl,.2f);
        if(splits!=want||steps) printf("cut round %d: %d splits, steps %d\n",round,splits,steps); CHECK(splits==want&&!steps&&!line.planet&&cut_flash<=0); CHECK(!!(one[0][0x1c]&8)==want&&!(one[1][0x1c]&8)); if(want){ CHECK(split_planet==one[0]&&fabsf(split_cut[1])>.99f&&fabsf(split_cut[0])<.02f&&fabsf(fabsf(split_off)-.4f/3)<.02f&&plays>3); } CHECK(dusk.going==(round>=4)); CHECK((*restart>21)==(round==5)); if(round==5){ earth=0; GLOBAL(BYTE*,EARTH)=NULL; } plays=0; }
      *(float*)(subs+RESTART_IN)=-1; *(int*)(subs+RESTART_IN)=-1; cut_planets=0; dusk.going=0; memcpy(eye,olde,12); steps=oldn; do_split=dress_split; do_play=play_effect; GLOBAL(BYTE*,PLAYER)=oldp; GLOBAL(BYTE*,EARTH)=oe; GLOBAL(int,TYPE_PLANET)=oldt; GLOBAL(int,TYPE_RING)=oldr; lists_o[11]=ol; lists_o[12]=orl; message[0]=0; message_until=0; }
}
static void test_map(void)
{
    static BYTE p[5][0x400]; static BYTE*list[5]; float axis[3]={.6f,0,.8f},one[16],two[16],at[5][3]={{0,0,0},{100,5,0},{0,300,40},{-38000,20,900},{7,7,-900}},move[3]={-400,1200,60},to[3],way[3]={1,0,0}; int i,k,oldk=GLOBAL(int,TYPE_PLANET); List oldl=lists_o[11]; static BYTE pl[0x1000]; BYTE*oldp=GLOBAL(BYTE*,PLAYER);
    GLOBAL(BYTE*,PLAYER)=pl; GLOBAL(int,TYPE_PLANET)=11; for(i=0;i<5;i++) list[i]=p[i]; lists_o[11].items=list; lists_o[11].count=5; do_refresh=fake_refresh; dusk.going=0;
    turn_matrix(axis,.3f,one); for(i=0;i<5;i++) set_planet(p[i],one,at[i],3+i);
    memset(&props,0,sizeof props); props.count=1; props.middle[0]=10; props.prop[0].way[0]=1; for(i=0;i<16;i+=5) props.matrix[i]=1; follow_map(); CHECK(marks[3].planet==p[3]); follow_map(); CHECK(props.middle[0]==10);
    /* one planet on its own is not the map */
    ((float*)(p[1]+0xa0))[1]+=30; follow_map(); CHECK(props.middle[0]==10); ((float*)(p[0]+0xa0))[1]+=30; follow_map(); CHECK(props.middle[0]==10&&props.middle[1]==0); ((float*)(p[0]+0xa0))[1]-=30; follow_map();  CHECK(props.middle[1]==0);
    /* everything turns and moves. A resized planet doesn't matter */
    turn_matrix(axis,1.1f,two); at[1][1]=35; for(i=0;i<5;i++){ float m[16],a[3]; times(one,two,m); for(k=0;k<3;k++) a[k]=at[i][0]*two[k]+at[i][1]*two[4+k]+at[i][2]*two[8+k]+move[k]; set_planet(p[i],m,a,i?3+i:9); }
    for(k=0;k<3;k++) to[k]=10*two[k]+move[k]; dusk.going=1; memcpy(dusk.at,props.middle,sizeof dusk.at); follow_map(); for(k=0;k<3;k++) CHECK(fabsf(dusk.at[k]-to[k])<.05f); CHECK(dusk.going); for(k=0;k<3;k++) CHECK(fabsf(props.middle[k]-to[k])<.05f&&fabsf(props.prop[0].way[k]-two[k])<1e-4f&&fabsf(props.matrix[k]-two[k])<1e-4f&&fabsf(props.matrix[12+k]-move[k])<.05f); (void)way;
    for(i=0;i<5;i++) ((float*)(p[i]+0xa0))[i%3]+=9000*(i+1); follow_map(); CHECK(!dusk.going);
    lists_o[11].count=1; follow_map(); CHECK(marks[0].planet==p[0]&&!marks[1].planet); props.count=0; follow_map(); CHECK(!marks[0].planet);
    /* the light of a star that's gone: it stays with its planets, also when they're away for a moment, and goes out near others */
    for(i=0;i<5;i++) *(const char**)(p[i]+8)=(const char*[]){"PLANET_1","PLANET_2","PLANET_3","PLANET_4","unnamed"}[i];
    list[0]=p[0]; list[1]=p[1]; lists_o[11].count=2; keep_light(props.middle,props.middle); follow_map(); follow_map(); CHECK(dusk.going&&dusk.known==2);
    lists_o[11].count=0; follow_map(); CHECK(dusk.going); lists_o[11].count=1; follow_map(); CHECK(dusk.going&&marks[0].planet==p[0]); follow_map();
    lists_o[11].count=0; follow_map(); list[0]=p[2]; list[1]=p[4]; lists_o[11].count=2; follow_map(); CHECK(!dusk.going);
    keep_light(props.middle,props.middle); memset(marks,0,sizeof marks); follow_map(); CHECK(dusk.going); follow_map(); list[0]=p[3]; list[1]=p[1]; follow_map(); CHECK(!dusk.going);        /* from one system to the next in one go */
    keep_light(props.middle,props.middle); memset(marks,0,sizeof marks); lists_o[11].count=0; follow_map(); CHECK(dusk.going); lists_o[11].count=2; follow_map(); CHECK(!dusk.going); for(i=0;i<5;i++) list[i]=p[i];
    lists_o[11]=oldl; GLOBAL(int,TYPE_PLANET)=oldk; GLOBAL(BYTE*,PLAYER)=oldp; do_refresh=refresh_planet;
    { float sun[3]={1,.8f,.5f},red[3]={1,.5f,.5f},red2[3]={1,.35f,.3f},blue[3]={.7f,.9f,1}; CHECK(star_kind(sun)==YELLOW&&star_kind(red)==RED&&star_kind(red2)==RED&&star_kind(blue)==BLUE); }
}

/* a trip: to a star of the galaxy, then to one of its planets, never to a star or a planet from our own solar system */
static void trip_step(BYTE*pl){ Sleep(350); run_trip(pl); }
static void test_trip(void)
{
    static BYTE pl[0x1000],scene[0x400],space[0x400],cloud[0x400],part_of[0x20],p[3][0x400]; static BYTE*spaces[1]={space},*list[3]={p[0],p[1],p[2]}; static float stars[3]={7000,-400,20}; static List li[200],*tab[200]; int i,olds=GLOBAL(int,TYPE_STARS),oldp=GLOBAL(int,TYPE_PLANET); float*at=(float*)(pl+0x194),one[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},spots[3][3]={{0,0,0},{500,0,90},{5,0,3}};
    for(i=0;i<200;i++) tab[i]=&li[i]; *(List***)(scene+0x1c)=tab; GLOBAL(int,TYPE_STARS)=13; GLOBAL(int,TYPE_PLANET)=11; do_refresh=fake_refresh; push.planet[0]=0;
    li[13].items=spaces; li[13].count=1; *(BYTE**)(space+0x23c)=cloud; *(BYTE**)(cloud+0x294)=part_of; *(float**)(cloud+0x1c)=stars; *(int*)(cloud+0x20)=*(int*)(part_of+0x10)=1; li[11].items=list;
    for(i=0;i<3;i++) set_planet(p[i],one,spots[i],2); *(int*)(p[0]+PLANET_KIND)=2; *(const char**)(p[2]+8)="mars"; for(i=0;i<3;i++) *(float*)(p[i]+SIZE)=2; ((float*)(pl+LOOKS_AT))[0]=1; *(BYTE**)(pl+PLAYER_SCENE)=scene;
    /* not before the game is done travelling: the planets are still the old ones */
    { static BYTE dest[8]; li[11].count=3; trip_next=TRIP_STAR; travelling=1; run_trip(pl); trip_step(pl); CHECK(trip_next==TRIP_STAR&&!at[0]); travelling=0; *(BYTE**)(pl+GOING_TO)=dest; trip_step(pl); CHECK(trip_next==TRIP_STAR); *(BYTE**)(pl+GOING_TO)=NULL; strcpy(go_on.city,"x"); trip_step(pl); CHECK(trip_next==TRIP_STAR); go_on.city[0]=0; run_trip(pl); CHECK(trip_next==TRIP_STAR); trip_step(pl); CHECK(trip_next==TRIP_PLANET); li[11].count=0; }
    trip_next=0; run_trip(pl); CHECK(!at[0]); trip_next=TRIP_STAR; run_trip(pl); trip_step(pl); CHECK(fabsf(at[0]-7000.1f)<.01f&&*(float*)(pl+0x36c)==at[0]&&*(float*)(pl+0xcb4)==at[0]&&*(float*)(pl+0xd10)==at[0]&&trip_next==TRIP_STAR);
    li[11].count=3; run_trip(pl); CHECK(trip_next==TRIP_PLANET); run_trip(pl); trip_step(pl); CHECK(trip_next==TRIP_CHECK&&fabsf(at[0]-492)<.01f&&at[2]==90); run_trip(pl); trip_step(pl); CHECK(!trip_next&&strstr(message,"new planet"));
    /* one with rings: planets without don't count, it goes on to the next star, and stays further away */
    { static BYTE ring[0x400]; static BYTE*rings[1]={ring}; int oldr=GLOBAL(int,TYPE_RING); GLOBAL(int,TYPE_RING)=12; li[12].items=rings; li[12].count=0; run_trip(pl); trip_ringed=1; CHECK(!random_planet(scene)); at[0]=0; trip_next=TRIP_STAR; run_trip(pl); trip_step(pl); CHECK(fabsf(at[0]-7000.1f)<.01f&&trip_next==TRIP_STAR); at[0]=5; trip_step(pl); CHECK(at[0]==5); Sleep(1300); run_trip(pl); CHECK(at[0]>7000&&trip_next==TRIP_STAR);
      li[12].count=1; ((float*)(ring+0x60))[0]=5; CHECK(!random_planet(scene)); ((float*)(ring+0x60))[0]=500; ((float*)(ring+0x60))[2]=90; CHECK(random_planet(scene)==p[1]); ring[0x1c]=8; CHECK(!random_planet(scene)); ring[0x1c]=0; run_trip(pl); CHECK(trip_next==TRIP_PLANET); run_trip(pl); trip_step(pl); CHECK(trip_next==TRIP_CHECK&&fabsf(at[0]-488)<.01f); run_trip(pl); trip_step(pl); CHECK(!trip_next&&strstr(message,"planet with rings")); trip_ringed=0; GLOBAL(int,TYPE_RING)=oldr; }
    message[0]=0; message_until=0; run_trip(pl); li[11].count=0; li[13].count=0; GLOBAL(int,TYPE_STARS)=olds; GLOBAL(int,TYPE_PLANET)=oldp; do_refresh=refresh_planet;
}

/* destroying a galaxy: only from outside, only the one you look at, only after holding, and the clouds keep their number of points */
static int rebuilt,dressed;
/* the buttons outside a galaxy: the real code around them is replaced by these ends */
static int buttons_end; static BYTE buttons_frame[0x140]; static DWORD buttons_ecx;
__attribute__((cdecl,force_align_arg_pointer)) void t_buttons(int end,BYTE*frame,DWORD ecx){ buttons_end=end; memcpy(buttons_frame,frame,sizeof buttons_frame); buttons_ecx=ecx; }
#define BUTTONS_BACK "movl %esp,%eax\n\tpushl %ecx\n\tpushl %eax\n\t"
__attribute__((naked)) void t_buttons_on(void){ __asm__(BUTTONS_BACK "pushl $1\n\tcall _t_buttons\n\tmovl %ebp,%esp\n\tpopl %ebx\n\tpopl %ebp\n\tret"); }
__attribute__((naked)) void t_buttons_off(void){ __asm__(BUTTONS_BACK "pushl $2\n\tcall _t_buttons\n\tmovl %ebp,%esp\n\tpopl %ebx\n\tpopl %ebp\n\tret"); }
__attribute__((naked)) void t_buttons_run(BYTE*player,int before){ __asm__("pushl %ebp\n\tpushl %ebx\n\tmovl %esp,%ebp\n\tmovl 12(%ebp),%ebx\n\tmovl 16(%ebp),%eax\n\tsubl $0x340,%esp\n\tmovb %al,0x137(%esp)\n\tmovb $1,0xa3(%esp)\n\tmovb $1,0x3b(%esp)\n\tmovb $0,0xcd(%esp)\n\tjmp _my_buttons"); }
/* one frame as the player's code does it: which buttons are down, and what's left of them after the mod */
static void frame_buttons(BYTE*pl,int left,int right){ static int right_before; int before=pl[HELD]; pl[HELD]=left; pl[LET_GO]=before&&!left; pl[0x6b6]=right; pl[0x6b7]=right_before&&!right; pl[0x6b8]=right&&!right_before; right_before=right; t_buttons_run(pl,before); if(buttons_end==2) memset(pl+HELD,0,5); }
static void galaxy_throw(BYTE*pl,float x){ static BYTE shot[0x400]; float at[3]={0},way[3]={x,0,0}; memset(shot,0,sizeof shot); my_set_up(shot,0,at,way,pl,1,.05f); CHECK((shot[0x1c]&8)!=0); }
static void fake_dress_galaxy(BYTE*s,const float*at){ CHECK(s==first_scene()&&steps==1&&at[0]==10); dressed++; props.galaxy=1; props.scene=s; }
static void fake_rebuild(BYTE**model,void*list){ struct{float*p;unsigned count,room;}*l=list; CHECK(l->count==*(unsigned*)(*model+0x20)&&steps==1); memcpy(*(float**)(*model+0x1c),l->p,l->count*12); rebuilt++; }

static void test_galaxy(void)
{
    static BYTE pl[0x1000],space[0x400],cloud[2][0x400],part_of[2][0x20]; static BYTE*spaces[1]={space}; static float near_ones[9]={0,0,0, 10,0,0, 5,100000,5},far_ones[6]={30,0,0, 13,9,0},nowhere_at[3]; int k,oldt=GLOBAL(int,TYPE_GALAXIES); List oldl=lists_o[13]; float at[3],eye[3]={4,0,0},x[3]={1,0,0},back[3]={-1,0,0}; Heap h={0}; BYTE*away=(BYTE*)space;
    memcpy(nowhere_at,AT(NOT_A_PLACE),12); GLOBAL(int,TYPE_GALAXIES)=13; lists_o[13].items=spaces; lists_o[13].count=1; for(k=0;k<2;k++){ *(BYTE**)(space+0x238+k*4)=cloud[k]; *(BYTE**)(cloud[k]+0x294)=part_of[k]; *(float**)(cloud[k]+0x1c)=k?near_ones:far_ones; *(int*)(cloud[k]+0x20)=*(int*)(part_of[k]+0x10)=k?3:2; }
    { static Star st[MOST_STARS]; static BYTE gm[0x300]; static float gp[9000*3]; static DWORD gc[9000]; static const DWORD three[3]={0xff0000ff,0xff20ff20,0xffff8000}; float tint[3][3],to[3]={.6f,.8f,0}; int got[3]={0},q; for(k=0;k<9000;k++){ gp[k*3]=5+cosf(k*.7f)*3*(k%100)/100; gp[k*3+1]=1; gp[k*3+2]=sinf(k*.7f)*3*(k%100)/100; gc[k]=three[k<3000?0:k<6000?1:2]; } CHECK(!read_stars(NULL,st,tint)&&!read_stars(gm,st,tint)); *(float**)(gm+0x1c)=gp; *(int*)(gm+0x20)=9000; CHECK(!read_stars(gm,st,tint)); *(DWORD**)(gm+0x40)=gc; *(int*)(gm+0x44)=9000;
      q=read_stars(gm,st,tint); CHECK(q==4500); for(k=0;k<q;k++){ got[st[k].colour]++; CHECK(fabsf(st[k].at[0])<1.2f&&fabsf(st[k].at[1])<1e-3f); } CHECK(got[0]==1500&&got[1]==1500&&got[2]==1500&&fabsf(tint[0][0]-1)<.01f&&fabsf(tint[1][1]-1)<.01f&&fabsf(tint[2][2]-1)<.01f); CHECK(put_stars(&h,st,q,1,2,3,.01f,glow_box,to)&&h.count==500*12); free(h.corner); memset(&h,0,sizeof h); CHECK(make_stars(st,200)==200&&put_stars(&h,st,200,-1,0,1,.01f,glow_box,to)&&h.count==200*12); } for(k=0;k<(int)h.count;k++) CHECK(fabsf(h.corner[k].at[1])<.2f&&dot(h.corner[k].at,h.corner[k].at)<1.3f); free(h.corner);
    CHECK(aimed_galaxy(eye,x,at)&&at[0]==10&&at[1]==0); CHECK(aimed_galaxy(eye,back,at)&&at[0]==0); eye[0]=9; CHECK(!aimed_galaxy(eye,x,at)); eye[0]=-9; CHECK(!aimed_galaxy(eye,back,at)); CHECK(!home_gone()); ((float*)(space+GALAXY_NEAREST))[0]=10;
    step_in=fake_in; step_out=fake_out; do_play=fake_play; do_rebuild=fake_rebuild; do_dress_galaxy=fake_dress_galaxy; trip_next=0; push.planet[0]=0; plays=0; steps=0; *(float*)(pl+0x194)=4; *(float*)(pl+LOOKS_AT)=1; *(BYTE**)(pl+PLAYER_SCENE)=first_scene();
    { BYTE*oldp=GLOBAL(BYTE*,PLAYER),mode=GLOBAL(BYTE,FREE_MODE),*cam=GLOBAL(BYTE*,CAMERA); void*go,*off; SetUpFn set=(SetUpFn)do_set_up_shot; int n;
      CHECK(connect_buttons()&&!connect_buttons()&&*AT(BUTTONS_OFF)==0xe9&&AT(BUTTONS_OFF)+5+*(int*)AT(BUTTONS_OFF+1)==(BYTE*)my_buttons&&buttons_go==AT(BUTTONS_ON)&&buttons_off==AT(0x5bfc65)); go=buttons_go; off=buttons_off; buttons_go=t_buttons_on; buttons_off=t_buttons_off;
      GLOBAL(BYTE*,PLAYER)=pl; GLOBAL(BYTE,FREE_MODE)=1; GLOBAL(BYTE*,CAMERA)=NULL; do_set_up_shot=t_set_up; do_new_shot=t_new_shot; shots=0; charge=0; memset(&galaxy_shot,0,sizeof galaxy_shot);
      watch_galaxies(pl,1/60.f); CHECK(strstr(message,"left mouse"));
      frame_buttons(pl,0,1); CHECK(buttons_end==1&&!pl[HELD]&&!pl[LET_GO]&&buttons_ecx==GLOBAL(DWORD,GAME)&&!buttons_frame[0xa3]&&!buttons_frame[0x3b]&&buttons_frame[0xcd]);      /* the right button does nothing out there */
      frame_buttons(pl,1,0); CHECK(pl[HELD]&&!pl[LET_GO]&&!pl[0x6b6]&&!pl[0x6b8]); for(k=0;k<9;k++) frame_buttons(pl,1,0); CHECK(pl[HELD]&&!pl[LET_GO]); *(float*)(pl+HOLD)=.5f; frame_buttons(pl,0,0); CHECK(!pl[HELD]&&!pl[LET_GO]);   /* too short */
      frame_buttons(pl,1,0); *(float*)(pl+HOLD)=1.6f; *(float*)(pl+RELOAD_LEFT)=3; frame_buttons(pl,0,0); CHECK(!pl[LET_GO]); *(float*)(pl+RELOAD_LEFT)=0; frame_buttons(pl,1,0); frame_buttons(pl,0,0); CHECK(!pl[HELD]&&pl[LET_GO]); frame_buttons(pl,0,0); CHECK(!pl[LET_GO]);
      frame_buttons(pl,1,0); typing=1; frame_buttons(pl,1,0); CHECK(buttons_end==2&&!pl[HELD]&&buttons_frame[0xa3]); typing=0; frame_buttons(pl,1,0); CHECK(buttons_end==1&&pl[HELD]); frame_buttons(pl,0,0);
      *(BYTE**)(pl+PLAYER_SCENE)=away; frame_buttons(pl,1,0); CHECK(buttons_end==2); frame_buttons(pl,0,0); *(BYTE**)(pl+PLAYER_SCENE)=first_scene(); GLOBAL(BYTE,FREE_MODE)=0; frame_buttons(pl,1,0); CHECK(buttons_end==2); frame_buttons(pl,0,0); GLOBAL(BYTE,FREE_MODE)=1;
      *(float*)(pl+LOOKS_AT+4)=9; galaxy_throw(pl,0); CHECK(!galaxy_shot.going&&strstr(message,"no galaxy there")); *(float*)(pl+LOOKS_AT+4)=0; charge=40; galaxy_throw(pl,1); CHECK(galaxy_shot.going&&galaxy_shot.at[0]==10&&charge==0); frame_buttons(pl,0,1); CHECK(buttons_end==2); frame_buttons(pl,0,0);
      /* VR controllers: "held" is the push, the frame after it fires, but only when the hands were charged just before, and once */
      { float*now=(float*)(GLOBAL(BYTE*,GAME)+PLAY_TIME),was=*now,*full=(float*)(pl+HANDS_FULL); is_hand_play=yes_hands; memset(&galaxy_shot,0,sizeof galaxy_shot); *now=50; *full=40; *(float*)(pl+HOLD)=0; frame_buttons(pl,1,0); frame_buttons(pl,1,0); CHECK(pl[HELD]&&!pl[LET_GO]); frame_buttons(pl,0,0); *full=49.9f; frame_buttons(pl,1,0); CHECK(!pl[LET_GO]); frame_buttons(pl,1,0); CHECK(pl[LET_GO]&&buttons_end==1); *(float*)(pl+RELOAD_LEFT)=1; frame_buttons(pl,1,0); CHECK(!pl[LET_GO]); *(float*)(pl+RELOAD_LEFT)=0;
        charge=40; galaxy_throw(pl,1); CHECK(galaxy_shot.going&&galaxy_shot.at[0]==10); memset(&galaxy_shot,0,sizeof galaxy_shot); frame_buttons(pl,1,0); CHECK(!pl[LET_GO]); frame_buttons(pl,0,0); *(float*)(pl+HANDS_TIME)=PLANET_HOLD+1; watch_game(pl,PLANET_HOLD-1); CHECK(strstr(message,"Look at a galaxy")); charge=0; is_hand_play=hand_play; *now=was; galaxy_shot.going=1; }
      /* the kick between the galaxies: no sudden speed, away from the galaxy until it's in view, everywhere else the game's own */
      { float speed[3]={5,0,0},*at=(float*)(pl+0x194),was[12],far_[3]={13,0,0},look[3]={1,0,0},gal[3]={10,0,0},x; static const int places[]={0x194,0x36c,0xcb4,0xd10}; int i,shot_was=galaxy_shot.going;
        for(i=0;i<4;i++) memcpy(was+i*3,pl+places[i],12);
        do_set_speed=count_kick; kicks=0; my_kick(pl,NULL,speed); CHECK(!kicks); *(BYTE**)(pl+PLAYER_SCENE)=away; my_kick(pl,NULL,speed); CHECK(kicks==1); *(BYTE**)(pl+PLAYER_SCENE)=first_scene(); do_set_speed=set_speed; galaxy_shot.going=0;
        x=at[0]=7; start_kick(at,look,gal); for(i=0;i<200;i++){ float b=at[0]; run_kick(pl,1/60.f); CHECK(at[0]<=b&&b-at[0]<.1f); if(!i) CHECK(b-at[0]<.01f); } CHECK(!kick.going&&fabs(at[0]-(10-KICK_VIEW))<.01&&at[1]==was[1]&&fabs(*(float*)(pl+0xd10)-was[9]-(at[0]-x))<.01);
        start_kick(at,look,far_); CHECK(kick.far_==KICK_LEAST&&kick.way[0]==-1); start_kick(at,look,NULL); CHECK(kick.far_==KICK_LEAST&&kick.way[0]==-1); run_kick(pl,0); CHECK(kick.time==0);
        *(BYTE**)(pl+PLAYER_SCENE)=away; x=at[0]; watch_galaxies(pl,1/60.f); CHECK(!kick.going&&at[0]==x); *(BYTE**)(pl+PLAYER_SCENE)=first_scene(); for(i=0;i<4;i++) memcpy(pl+places[i],was+i*3,12); galaxy_shot.going=shot_was; }
      *(BYTE**)(pl+PLAYER_SCENE)=away; watch_galaxies(pl,1/60.f); CHECK(!galaxy_shot.going&&!dressed); *(BYTE**)(pl+PLAYER_SCENE)=first_scene();
      charge=29; galaxy_throw(pl,1); CHECK(!galaxy_shot.going&&charge==0&&strstr(message,"Too weak")); shots=2; charge=3; memset(shots3,0,sizeof shots3); shot_sets=shot_news=0; galaxy_throw(pl,1); CHECK(!galaxy_shot.going&&volley.count==3); charge=31; galaxy_throw(pl,1); CHECK(galaxy_shot.going&&volley.count==0); shots=0; volley.count=0; for(n=0;n<50;n++) watch_galaxies(pl,1/60.f); CHECK(!dressed); for(;n<62;n++) watch_galaxies(pl,1/60.f); CHECK(dressed==1&&ruin.going&&!galaxy_shot.going&&props_scene()==first_scene());
      buttons_go=go; buttons_off=off; do_set_up_shot=(void*)set; do_new_shot=new_shot; GLOBAL(BYTE*,PLAYER)=oldp; GLOBAL(BYTE,FREE_MODE)=mode; GLOBAL(BYTE*,CAMERA)=cam; memset(extra_megatons,0,sizeof extra_megatons); }
    for(k=0;k<280;k++){ run_ruin(pl,1/60.f); watch_galaxies(pl,1/60.f); } CHECK(!rebuilt&&near_ones[3]==10&&near_ones[4]==0&&plays>3); for(;k<310;k++) run_ruin(pl,1/60.f); CHECK(rebuilt==1&&ruin.gone&&near_ones[3]==10&&near_ones[4]==100000&&near_ones[1]==0&&!memcmp(space+0x220,nowhere_at,12)&&flashed>.8f&&!steps&&!home_gone()&&strstr(message,"galaxy is gone"));
    CHECK(!space[0x275]&&((float*)(space+GALAXY_NEAREST))[1]==100000); for(;k<700;k++) run_ruin(pl,1/60.f); CHECK(!ruin.going&&flashed==0&&plays<20); for(k=0;k<400;k++) watch_galaxies(pl,1/60.f); CHECK(dressed==1); eye[0]=4; CHECK(!aimed_galaxy(eye,x,at)); CHECK(!remove_galaxy(ruin.at));
    /* going in, or travelling away, before it bursts saves it */
    near_ones[4]=0; memset(&ruin,0,sizeof ruin); start_ruin(near_ones+3); run_ruin(pl,1); *(BYTE**)(pl+PLAYER_SCENE)=away; run_ruin(pl,1); CHECK(!ruin.going&&near_ones[4]==0&&!steps); *(BYTE**)(pl+PLAYER_SCENE)=first_scene(); start_ruin(near_ones+3); run_ruin(pl,4.9f); CHECK(flashed>.5f); stop_breaking(); CHECK(!ruin.going&&flashed==0); run_ruin(pl,1); CHECK(near_ones[4]==0);
    /* the Milky Way takes every place with a name with it */
    near_ones[1]=100000; CHECK(home_gone()); strcpy(want_city,"earth"); runs=0; run_commands=fake_run; do_jobs(); CHECK(!runs&&!want_city[0]&&strstr(message,"any more")); near_ones[1]=0; CHECK(!home_gone());
    run_commands=run; order[0]=0; message[0]=0; message_until=0; memset(&props,0,sizeof props); memset(&ruin,0,sizeof ruin); do_play=play_effect; do_rebuild=rebuild_points; do_dress_galaxy=dress_galaxy; lists_o[13]=oldl; GLOBAL(int,TYPE_GALAXIES)=oldt; plays=runs=0;
}
/* enemies that die high up fall, and blow up where they land */
static float fall_ground; static int fall_calls,fall_moves,fall_house,fall_crashes; static float fall_ball[4];
static void fall_play(const char*n,const float*at,float size,unsigned p,unsigned s){ (void)at; CHECK(!strcmp(n,BUILDING_BLAST)&&size>=3&&size<=10&&!p&&!s); plays++; }
static float fall_height(const float*at){ return at[1]-fall_ground; }
static int fall_houses(const float*b,unsigned*f,int n){ (void)n; if(!fall_house||b[1]>150) return 0; f[0]=7; return 1; }
static void fall_crash(const float*b,const float*in,float st){ (void)in; CHECK(st>0&&st<=1); memcpy(fall_ball,b,16); fall_crashes++; }
static void fall_move(BYTE*o,const float*at,const float*sp){ (void)sp; CHECK(at==(float*)(o+UFO_PLACE)); fall_moves++; }
static char __attribute__((fastcall)) fall_states(BYTE*st,void*u,int what,int state,void*a,void*b)      /* like the game's: moves it, and it's over after UFO_LASTS */
{ BYTE*f=st-UFO_STATE; float*v=(float*)(f+UFO_SPEED),*at=(float*)(f+UFO_PLACE); int i; (void)u;(void)a;(void)b; fall_calls++; if(state==8&&what==0){ for(i=0;i<3;i++) at[i]+=v[i]+((float*)(f+UFO_PUSH))[i]; if(*(float*)(f+UFO_LASTS)<=0) f[UFO_GONE]=1; } return 1; }
static void test_fall(void)
{
    static BYTE f[0x800]; BYTE*g=GLOBAL(BYTE*,GAME),mode=GLOBAL(BYTE,FREE_MODE); float dt=*(float*)(g+0x25c),*at=(float*)(f+UFO_PLACE),*box=(float*)(f+BOX),*v=(float*)(f+UFO_SPEED),last; StatesFn rs=real_ufo_states; int i,round,(*db)(const float*,unsigned*,int)=do_buildings; void(*dc)(const float*,const float*,float)=do_crash; BYTE*s=f+UFO_STATE;
    CHECK(AT(HEIGHT_AT)[0]==0xa1&&AT(MOVE_OBJECT)[0]==0x55&&AT(TURN_OF)[0]==0x56&&*(DWORD*)AT(UFO_STATES_SLOT)); real_ufo_states=(StatesFn)fall_states; do_height=fall_height; do_move=fall_move; do_buildings=fall_houses; do_crash=fall_crash; do_play=fall_play; *(float*)(g+0x25c)=1/60.f; GLOBAL(BYTE,FREE_MODE)=1; breaking_until=0;
    for(round=0;round<6;round++){ float size=round==1?80:20; memset(f,0,sizeof f); memset(falling,0,sizeof falling); at[1]=round==3?25:300; for(i=0;i<3;i++){ box[i]=at[i]-size/2; box[3+i]=at[i]+size/2; } v[0]=2; *(float*)(f+UFO_LASTS)=round==5?0:1.5f; fall_house=round==2; fall_calls=fall_moves=fall_crashes=plays=0; GLOBAL(BYTE,FREE_MODE)=round!=4; my_ufo_states(s,0,1,8,0,0); CHECK(fall_calls==1);
        if(round==3||round==4){ CHECK(!falling[0].ufo&&*(float*)(f+UFO_LASTS)==1.5f&&!f[UFO_STEADY]); my_ufo_states(s,0,0,8,0,0); CHECK(fall_calls==2&&!fall_crashes&&at[0]==2); continue; }
        CHECK(falling[0].ufo==f&&f[UFO_STEADY]&&falling[0].big==(round==1)&&!f[UFO_GONE]); last=at[1]; for(i=0;i<1500&&!f[UFO_GONE];i++){ my_ufo_states(s,0,0,8,0,0); my_ufo_states(s,0,2,8,0,0); if(round==1) fall_calls--; CHECK(at[1]<=last); last=at[1]; }
        CHECK(f[UFO_GONE]&&!falling[0].ufo&&fall_crashes==1&&at[0]>20&&at[0]<250&&i>120&&i<400); CHECK(round==2?fall_ball[1]<=150&&fall_ball[1]>140:at[1]-size/2>-3&&at[1]-size/2<4); CHECK(fall_ball[3]>=18&&fall_ball[3]<=45); CHECK(round==1?fall_moves>100&&plays>5&&fall_calls==2:!fall_moves&&plays==1); }
    GLOBAL(BYTE,FREE_MODE)=1; memset(f,0,sizeof f); at[1]=300; for(i=0;i<3;i++){ box[i]=at[i]-10; box[3+i]=at[i]+10; } my_ufo_states(s,0,1,8,0,0); CHECK(falling[0].ufo==f); my_ufo_states(s,0,3,8,0,0); CHECK(falling[0].ufo==f); { float y=at[1]; my_ufo_states(s,0,0,8,0,0); CHECK(at[1]<y); } my_ufo_states(s,0,1,9,0,0); CHECK(!falling[0].ufo); my_ufo_states(s,0,1,1,0,0); CHECK(!falling[0].ufo);
    real_ufo_states=rs; do_height=game_height; do_move=game_move; do_buildings=db; do_crash=dc; do_play=play_effect; plays=0; *(float*)(g+0x25c)=dt; GLOBAL(BYTE,FREE_MODE)=mode; memset(falling,0,sizeof falling);
}

/* the wanted level: it rises and falls, enemies come after him and ram him, the ones with a ray fire, and none of it when it's off */
static int w_kills,w_moves,w_knocks,w_rays,w_shines,w_plays; static float w_way[3],w_wide; static void w_kill(BYTE*u,const float*at){ (void)at; w_kills++; *(int*)(u+UFO_STATE_NOW)=8; } static void w_move(BYTE*u,const float*at,const float*q){ CHECK(fabsf(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]-1)<.01f&&(q[3]==1||hunters[0].job==BURROWS||hunters[0].team||hunters[1].team)); w_moves++; memcpy(u+0x60,at,12); } static void w_speed(void*p,const float*v){ (void)p; w_knocks++; memcpy(w_way,v,12); }
static void __thiscall w_ray(void*l,const float*f,const float*to,float wide,void*look,void*c,int a,float b){ (void)l;(void)f;(void)to;(void)look;(void)c; CHECK(a==-1&&b==-1); w_rays++; w_wide=wide; } static void w_shine(const float*at,const float*c,float z){ (void)at;(void)c;(void)z; w_shines++; } static void w_play(const char*n,const float*at,float z,unsigned a,unsigned b){ (void)n;(void)at;(void)z;(void)a;(void)b; w_plays++; }
float*mv_place; void*mv_this,*mv_turn; __attribute__((naked)) void mv_stub(void){ __asm__("movl %ecx, _mv_this\n\tmovl 8(%ebp), %eax\n\tmovl %eax, _mv_place\n\tmovl 12(%ebp), %eax\n\tmovl %eax, _mv_turn\n\tmovl %ebp, %esp\n\tpopl %ebp\n\tret $8"); }
static void save_pic(int c,const char*name){ FILE*f=fopen(name,"wb"); if(f){ fwrite(&pic_w[c],4,1,f); fwrite(&pic_h[c],4,1,f); fwrite(pic[c],4,pic_w[c]*pic_h[c],f); fclose(f); } }
static void test_hud(void)
{
    int n,k; float h=health.left; rogue.on=1; start_wave(3); waves.alive=2; score.points=1234; health.left=60; show_hud(1); CHECK(pics[TOP_LEFT]&&pics[TOP_RIGHT]&&pic_size[0]>.02f&&pic_size[0]<.06f); save_pic(0,"build/bar.raw"); save_pic(1,"build/stars.raw"); n=pic_draws; show_hud(1); CHECK(pic_draws==n);
#define PIX(c,x,y) pic[c][(y)*pic_w[c]+(x)]
    for(k=0;k<5;k++){ unsigned p=PIX(1,8+30+60*k,36); (void)p; } CHECK(!PIX(1,0,0)&&PIX(0,0,0)==0xff000000&&PIX(0,3,3)==0xffffffff&&PIX(0,238,3)==0xffffffff&&PIX(0,239,3)==0xff000000); { unsigned a=PIX(0,120,32); CHECK(PIX(0,120,19)==a&&PIX(0,120,10)!=a&&(a>>16&255)>100&&(a>>16&255)<130&&(a>>8&255)<5&&(a&255)>200&&a>>24==255); }
    for(k=0;k<40000&&k<pic_w[0]*pic_h[0];k++){ unsigned p=pic[0][k],a=p>>24; CHECK((p>>16&255)<=a&&(p>>8&255)<=a&&(p&255)<=a); }
    health.left=20; show_hud(1); CHECK(pic_draws==n+1&&PIX(0,80,3)==0xffffffff&&PIX(0,84,3)==0xff000000); save_pic(0,"build/bar_low.raw"); waves.alive=1; show_hud(1); CHECK(pic_draws==n+2); rogue.on=0; memset(&score,0,sizeof score); show_hud(0); CHECK(!pics[0]&&!pics[1]); n=pic_draws; show_hud(0); CHECK(pic_draws==n); memset(&waves,0,sizeof waves); health.left=h;
}
static int city_hits; static int ship_cuts, ship_cut_bad, cut_works;      /* when it doesn't work, the enemy just dies */
static int fake_ship_cut(BYTE *player, BYTE *ufo, const float *way, const float *through) { int i; (void)player; (void)through; ship_cuts++; for (i = 0; i < COUNT(hunters) && hunters[i].ufo != ufo; i++) {} if (i == COUNT(hunters) || hunters[i].kind == SHIP_KIND || !(fabsf(dot(way, way) - 1) < .01f) || fabsf(dot(way, ship_cut.way)) > .01f) { ship_cut_bad++; return 0; } return cut_works; }
static int hum_on, hum_most, hum_starts, hum_rays, hum_bad, hum_dead; static BYTE hum_object[0x200];
static BYTE *fake_hum(const char *name, const float *at) { hum_starts++; hum_rays += name == RAY_HUM; if (++hum_on > hum_most) hum_most = hum_on; if (!(fabsf(at[0]) < 5000 && fabsf(at[1]) < 5000)) hum_bad++; return hum_object; }
static int fake_move_hum(BYTE *object, void *kind, const float *at) { (void)kind; if (object != hum_object) hum_bad++; if (hum_dead) { hum_on--; return 0; } if (!at) hum_on--; return 1; }
static int damage_quiet; static void __cdecl fake_damage(const char *n, const float *b, float f, float m, int k, const float *w) { (void)n;(void)b;(void)w; if (quiet == 1 && f == 2 && m == 3 && k == 4) damage_quiet++; }
static void __cdecl fake_touch_damage(DWORD a, DWORD b, DWORD c) { if (quiet == 1 && a == 1 && b == 2 && c == 3) damage_quiet++; }
static int slices_seen; static float slice_plane[4], slice_ball[4];
static void count_slice(const float *plane, const float *ball) { slices_seen++; memcpy(slice_plane, plane, 16); memcpy(slice_ball, ball, 16); CHECK(fabsf(dot(plane, ball) + plane[3]) < 1 && ball[3] >= SLICE_REACH && ball[3] <= 45 && fabsf(dot(plane, plane) - 1) < .01f && quiet == 1); }
static int raid_houses(const float *ball, unsigned *found, int most) { (void)most; found[0] = 1; return ball[1] - (do_height(ball) < 1e6f ? ball[1] - do_height(ball) : 0) < 100; }
static int square_house(const float *ball, unsigned *found, int most) { (void)most; found[0] = 7; return fabsf(ball[0]) < 20 + ball[3] / 2 && fabsf(ball[2]) < 20 + ball[3] / 2; }
static int no_houses(const float *ball, unsigned *found, int most) { (void)ball; (void)found; (void)most; return 0; }
static void no_crash(const float*b,const float*i,float s){ (void)i; CHECK(b[3]>1&&s>0); city_hits++; } static int w_attacks,w_removed; static char __thiscall w_attack(BYTE*c,float s){ (void)c; CHECK(s==.5f); w_attacks++; return 7; } static void w_remove(BYTE*sc,BYTE*u){ CHECK(sc==inner&&u); w_removed++; }
static int w_killed_n; static void __thiscall w_killed(BYTE*u,const float*a,const void*b,int c,const void*e){ (void)u;(void)a;(void)b;(void)c;(void)e; w_killed_n++; }
static float s_push[3]; static int s_pushes; static void s_speed(void*p,const float*v){ (void)p; memcpy(s_push,v,12); s_pushes++; }
/* the waves themselves, the bosses and the three later kinds */
static void test_waves(BYTE *pl, List *list, BYTE **all, float d)
{
    BYTE*u=all[0]; float*at=(float*)(pl+0x194),*p=(float*)(u+0x60),e[3]={300,300,0}; int n,k,hits,here[COUNT(enemies)]={0},seen[COUNT(enemies)]; void(*ss)(void*,const float*)=do_set_speed; do_set_speed=s_speed;
#define FRESH(which) do{ memset(hunters,0,sizeof hunters); memset(bolts,0,sizeof bolts); list->count=0; health.beaten=0; health.left=1e6f; waves.wait=1e9f; waves.shop=0; *(int*)(u+UFO_STATE_NOW)=0; at[0]=at[2]=0; at[1]=300; p[0]=300; p[1]=300; p[2]=0; before_spawn(which); list->count=1; run_enemies(pl,d); CHECK(hunters[0].ufo==u&&hunters[0].kind==(which)); w_kills=0; s_pushes=0; }while(0)
    /* harder, bosses, short waves, and it never stops */
    CHECK(wave_harder(1)==1&&fabsf(wave_harder(20)-1.95f)<.001f&&wave_harder(21)>2.1f&&wave_harder(99)==10); for(n=2;n<60;n++) CHECK(wave_harder(n)>=wave_harder(n-1)&&wave_size(n)>=3&&wave_at_once(n)>=2&&wave_at_once(n)<=10);
    for(n=1;n<60;n++){ start_wave(n); for(hits=k=0;k<COUNT(boss_kinds);k++) hits+=waves.bosses>>k&1; CHECK(hits==bosses_in(n)&&hits==(n%5?0:n<20?1:n==25?2:3)&&strlen(banner.small)<sizeof banner.small-1); if(n%5==1&&n>5) CHECK(wave_size(n)<wave_size(n+1)); }
    start_wave(5); show_wave(); CHECK(waves.bosses==1&&strstr(banner.big,"BOSS WAVE 5")&&strstr(banner.small,"Drill and 3 others")); start_wave(10); CHECK(waves.bosses==2); start_wave(15); CHECK(waves.bosses==4); start_wave(20); show_wave(); CHECK(waves.bosses==11&&!strcmp(banner.big,"FINAL WAVE")&&strstr(banner.small,"Drill, Butcher, Drop and 7 others")); start_wave(7); show_wave(); CHECK(strstr(banner.small,"New: Crown"));
    /* the slow field: half as fast close to him, as fast as ever further away */
    { float v[4]; for(n=0;n<4;n++){ int on=rogue.on; rogue.on=1; FRESH(5); rogue.level[BUY_SLOW]=n&1?3:0; p[0]=n<2?390:3000; hunters[0].steered=0; hunters[0].age=2; for(k=0;k<60;k++){ p[0]=n<2?390:3000; hunters[0].steered=0; run_enemies(pl,d); } v[n]=sqrtf(dot(hunters[0].speed,hunters[0].speed)); rogue.level[BUY_SLOW]=0; rogue.on=on; } printf("slow field: %.0f %.0f, far %.0f %.0f m/s\n",v[0],v[1],v[2],v[3]); CHECK(v[0]>50&&fabsf(v[1]/v[0]-.5f)<.05f&&fabsf(v[3]/v[2]-1)<.01f); }
    /* every kind comes from its own wave on, and the new one comes first */
    for(n=1;n<30;n++){ start_wave(n); waves.bosses=0; memset(seen,0,sizeof seen); k=pick_kind(here); for(hits=0;hits<COUNT(wave_kinds);hits++) if(n>1&&wave_kinds[hits].from==n) CHECK(k==wave_kinds[hits].kind); for(k=0;k<2000;k++) seen[pick_kind(here)]++; for(k=0;k<COUNT(wave_kinds);k++) CHECK(!!seen[wave_kinds[k].kind]==(wave_kinds[k].from<=n)); }
    start_wave(20); CHECK(pick_kind(here)==boss_kinds[0]); here[13]=3; waves.bosses=0; waves.debut=1; for(k=0;k<500;k++) CHECK(pick_kind(here)!=13); here[13]=0;
    /* a hit takes more later on */
    start_wave(20); health.beaten=0; health.left=100; hurt(10); CHECK(fabsf(health.left-80.5f)<.01f); waves.harder=1;
    /* the turning ray: hits one who stays in its plane, once a turn. Not one who goes up */
    FRESH(7); CHECK(hunters[0].job==SPINS&&!hunters[0].boss); health.left=100; for(n=0;n<440;n++){ run_enemies(pl,d); if(n==270){ w_rays=0; draw_lasers(pl); CHECK(w_rays==RING_PARTS); } if(n==340){ w_rays=0; draw_lasers(pl); CHECK(w_rays==2); } } CHECK(health.left==80&&strstr(message,"over or under"));
    FRESH(7); health.left=100; for(n=0;n<440;n++){ if(n>290&&n<320) at[1]+=2; run_enemies(pl,d); } CHECK(health.left==100);
    { float a[3],side[3]; memset(hunters,0,sizeof hunters); hunters[0].end[1]=1; spin_plane(0,a,side); CHECK(fabsf(dot(side,side)-1)<.001f); }
    /* it pulls him to it, then comes */
    FRESH(8); for(n=0;n<600&&!s_pushes;n++) run_enemies(pl,d); CHECK(n>280&&n<380&&s_push[0]>3&&strstr(message,"pulls you")); for(n=0;n<180&&!w_kills;n++) run_enemies(pl,d); CHECK(w_kills==1&&health.left<1e6f);
    /* a fan of shots, and it's somewhere else after it */
    FRESH(13); for(n=0;n<600&&!bolts[0].left;n++){ memcpy(e,p,12); run_enemies(pl,d); } for(hits=k=0;k<COUNT(bolts);k++) hits+=bolts[k].left>0; CHECK(hits==FAN_SHOTS&&apart(e,p)>200&&apart(p,at)>300&&apart(p,at)<520); hunters[0].ufo=NULL; list->count=0; health.left=100; for(n=0;n<90;n++) run_enemies(pl,d); CHECK(health.left<100&&health.left>=100-BOLT_HURTS*3);
    /* the bosses: they take many hits and don't die when they touch him */
    start_wave(5); waves.harder=1; waves.bosses=2; FRESH(17); CHECK(hunters[0].boss&&!waves.bosses&&hunters[0].lives==10); show_hud(1); for(n=0;n<600&&!s_pushes;n++) run_enemies(pl,d); CHECK(s_pushes==1&&!w_kills&&health.left==1e6f-30&&hunters[0].ufo==u&&strstr(message,"Butcher")); for(n=0;n<120;n++) run_enemies(pl,d); CHECK(s_pushes==1&&apart(p,at)>150); for(n=0;n<600&&s_pushes<2;n++) run_enemies(pl,d); CHECK(s_pushes==2);
    { void(__thiscall*ki)(BYTE*,const float*,const void*,int,const void*)=kill_it; kill_it=(void*)w_killed; w_killed_n=0; for(n=0;n<9;n++){ hunters[0].age+=1; my_kill(u,at,NULL,0,NULL); } CHECK(!w_killed_n&&hunters[0].lives==1&&strstr(message,"Butcher takes 1 more hit")); hunters[0].age+=1; my_kill(u,at,NULL,0,NULL); CHECK(w_killed_n==1); kill_it=ki; }
    memset(&score,0,sizeof score); *(int*)(u+UFO_STATE_NOW)=8; run_enemies(pl,d); CHECK(score.points==1000&&!hunters[0].ufo);
    { float top=-1e9f,low=1e9f,v,was=0,g; int jumps=0,b=0,air=0,big=0; start_wave(5); waves.harder=1; FRESH(6); CHECK(hunters[0].boss&&hunters[0].job==BURROWS&&!(waves.bosses&1)); for(n=0;n<70;n++) run_enemies(pl,d); CHECK(hunters[0].steered&&p[1]<0&&apart(p,at)>700);
      for(n=0;n<1200;n++){ int hb=hunters[0].burst; g=hunters[0].speed[1]; run_enemies(pl,d); if(hunters[0].burst==2&&hb==2){ air++; CHECK(fabsf(hunters[0].speed[1]-g+WORM_PULL*d)<.01f||(hunters[0].speed[1]==g&&hunters[0].rest>2.9f)); } if(hb!=2&&hunters[0].burst==2){ jumps++; CHECK(p[1]<0&&hunters[0].speed[1]>200&&hunters[0].speed[1]<260); } if(hb==2&&hunters[0].burst==0) b++; if(p[1]>top) top=p[1]; if(p[1]<low) low=p[1]; }
      CHECK(jumps>=1&&b>=1&&air>120&&top>300&&top<345&&low>-400&&s_pushes>=1&&strstr(message,"Drill rammed")&&!w_kills);
      { float to[3]={0,0,0},his[3]={0},sp[3],pp[3]={200,-80,0},best=1e9f; to[1]=900; aim_jump(pp,to,his,sp); for(n=0;n<2000;n++){ sp[1]-=WORM_PULL*.005f; for(k=0;k<3;k++) pp[k]+=sp[k]*.005f; v=apart(pp,to); if(v<best) best=v; } CHECK(best<8); to[1]=9000; pp[0]=200; pp[1]=-80; pp[2]=0; aim_jump(pp,to,his,sp); CHECK(sp[1]<470&&sp[1]>400); }
      { float o[3]={0,0,0}; hunters[0].burst=2; hunters[0].time=1; memset(hunters[0].out,0,12); CHECK(worm_did_it(o)); o[0]=100; CHECK(!worm_did_it(o)); o[0]=0; hunters[0].time=2; CHECK(!worm_did_it(o)); }
      at[0]=9000; hunters[0].steered=0; hunters[0].burst=0; run_enemies(pl,d); CHECK(p[1]<0&&fabsf(sqrtf((p[0]-9000)*(p[0]-9000)+p[2]*p[2])-WORM_STARTS)<20); at[0]=0; (void)was;(void)big; }
    FRESH(14); health.left=100; for(n=0;n<600&&!hunters[0].on;n++) run_enemies(pl,d); CHECK(hunters[0].on); for(n=0;n<240&&health.left==100;n++) run_enemies(pl,d); CHECK(health.left<100&&!w_kills);
    FRESH(10); { float top=0; for(n=0;n<900&&!s_pushes;n++){ run_enemies(pl,d); if(p[1]>top) top=p[1]; } CHECK(s_pushes==1&&top>500&&health.left==1e6f-SLAM_HURTS&&strstr(message,"slammed")); }
    FRESH(10); for(n=0;n<900&&hunters[0].burst<2;n++) run_enemies(pl,d); at[0]+=400; for(n=0;n<100;n++) run_enemies(pl,d); CHECK(!s_pushes&&health.left==1e6f);
    /* a boss that's left behind comes again */
    start_wave(5); FRESH(6); k=waves.to_come; CHECK(!waves.bosses); list->count=0; run_enemies(pl,d); CHECK(waves.bosses==1&&waves.to_come==k+1);
    /* the last wave is won, the shop comes a moment later, and it goes on */
    k=arena.there; arena.there=1; start_wave(LAST_WAVE); waves.to_come=0; waves.wait=0; want_spawn=0; spawned.kind=-1; memset(hunters,0,sizeof hunters); run_enemies(pl,d); CHECK(waves.won&&!waves.shop&&!strcmp(banner.big,"YOU WON")); for(n=0;n<400;n++) run_enemies(pl,d); CHECK(!waves.shop); for(n=0;n<60;n++) run_enemies(pl,d); CHECK(waves.shop); arena.there=k; start_wave(21); CHECK(!waves.won&&waves.to_come==wave_size(21));
    memset(hunters,0,sizeof hunters); memset(bolts,0,sizeof bolts); list->count=0; memset(&score,0,sizeof score); want_spawn=0; next_kind=-1; message_until=0; at[0]=at[2]=0; at[1]=300; do_set_speed=ss; start_wave(9); waves.harder=1; health.left=1e9f; banner.until=0;
}
/* bosses that are hit, and enemies cut in half */
static int sl_kills,sl_removes,sl_steps,sl_made,sl_whole,sl_cut,sl_x; static BYTE sl_obj[64][0x200]; static BYTE*sl_all[64]; static float sl_last[16];
static void sl_kill(BYTE*u,const float*w){ (void)u;(void)w; sl_kills++; }
static BYTE pit_piece[0x400]; static int pit_there,pits_made; static BYTE*no_pit(BYTE*like,float wide){ (void)like; pits_made++; return pit_there&&wide>0?pit_piece:NULL; }
static void sl_remove(BYTE*s,BYTE*u){ (void)s;(void)u; sl_removes++; }
static void sl_in(BYTE*a,BYTE*b){ (void)a;(void)b; sl_steps++; }
static void sl_out(BYTE*a){ (void)a; sl_steps--; }
static BYTE*sl_new(void){ BYTE*o; CHECK(sl_steps==1&&sl_made<64); o=sl_obj[sl_made]; sl_all[sl_made++]=o; return o; }
static BYTE*sl_w(BYTE*m){ (void)m; sl_whole++; return sl_new(); }
static BYTE*sl_c(BYTE*m,const float*w,float off,float side,float size){ (void)m; CHECK(fabsf(dot(w,w)-1)<1e-3f&&size>0&&fabsf(side)==1&&fabsf(off)<100); sl_cut++; return sl_new(); }
static void sl_mat(BYTE*o,float*m){ memset(m,0,64); m[0]=m[5]=m[10]=m[15]=1; memcpy(m+12,o+0x70,12); }
static void sl_play(const char*n,const float*at,float size,unsigned p,unsigned q){ plays++; CHECK((!strcmp(n,BUILDING_BLAST)||!strcmp(n,EARTH_FLIES)||!strcmp(n,DUST_FLIES))&&isfinite(at[1])&&size>=.15f&&size<=10&&!p&&!q); }
static void sl_place(BYTE*o,const float*m){ (void)o; memcpy(sl_last,m,64); }
static float h_much; static int __thiscall h_hurt(BYTE*d_,const float*a,const float*w,float much,int s_,const char*by){ (void)d_;(void)a;(void)w;(void)s_;(void)by; h_much=much; return 1; }
static void test_slice(void)
{
    static BYTE pl[0x1000],u[2][0x800],kid[2][0x200],mod[0x300],shot[0x400],scene[0x400]; static float pts[24]; static BYTE*all[2]={u[0],u[1]};
    BYTE*oldp=GLOBAL(BYTE*,PLAYER),mode=GLOBAL(BYTE,FREE_MODE); int i,k,n,round; void(*dk)(BYTE*,const float*)=do_kill; void(*dr)(BYTE*,BYTE*)=do_remove; void(*pp)(BYTE*,const float*)=do_place_prop; void(*dc)(const float*,const float*,float)=do_crash; int(*db)(const float*,unsigned*,int)=do_buildings; void(*si)(BYTE*,BYTE*)=step_in,(*so)(BYTE*)=step_out; float d=1/60.f,*eye=(float*)(pl+0x194),*way=(float*)(pl+BEAM_WAY),*box=(float*)(u[0]+BOX);
    do_kill=sl_kill; do_remove=sl_remove; do_height=fall_height; do_crash=fall_crash; do_buildings=fall_houses; do_play=sl_play; fall_house=0; GLOBAL(BYTE*,PLAYER)=pl; GLOBAL(BYTE,FREE_MODE)=1; breaking_until=0;
    /* a boss: a shot takes 1, a megaton 3, one that misses nothing, and heat vision 1 each 0.4 s */
    forget_enemies(); memset(u,0,sizeof u); for(k=0;k<3;k++){ box[k]=-10; box[3+k]=10; } hunters[0].ufo=u[0]; hunters[0].boss=1; hunters[0].lives=10; hunters[0].half=10; rogue.on=1;
    memset(shot,0,sizeof shot); *(int*)(shot+SHOT_KIND)=0; ((float*)(shot+SHOT_HIT_AT))[0]=12; ((float*)(shot+SHOT_AT))[0]=500; shot_landed(shot); CHECK(hunters[0].lives==9); *(int*)(shot+SHOT_KIND)=1; shot_landed(shot); CHECK(hunters[0].lives==6);
    ((float*)(shot+SHOT_HIT_AT))[0]=40; shot_landed(shot); CHECK(hunters[0].lives==6); rogue.on=0; ((float*)(shot+SHOT_HIT_AT))[0]=0; shot_landed(shot); CHECK(hunters[0].lives==6); rogue.on=1; hunters[0].boss=0; shot_landed(shot); CHECK(hunters[0].lives==6); hunters[0].boss=1;
    eye[0]=-300; ((float*)(pl+BEAM_END))[0]=300; hunters[0].age=5; hunters[0].hit_at=0; burn_boss(pl,0); CHECK(hunters[0].lives==6); *(float*)(pl+BEAM_ON)=1; for(n=0;n<60;n++){ hunters[0].age+=d; burn_boss(pl,0); } CHECK(hunters[0].lives==3); ((float*)(pl+BEAM_END))[1]=300; hunters[0].age+=9; burn_boss(pl,0); CHECK(hunters[0].lives==3&&!sl_kills);
    hit_boss(0,3); CHECK(sl_kills==1&&hunters[0].lives==1); *(int*)(u[0]+UFO_STATE_NOW)=UFO_DYING; hit_boss(0,3); CHECK(sl_kills==1); forget_enemies(); rogue.on=0;
    /* a kill hits the closest one near it, and that one doesn't pass it on */
    { static BYTE u[3][0x800]; rogue.on=1; memset(rogue.level,0,sizeof rogue.level); for(i=0;i<3;i++){ hunters[i].ufo=u[i]; hunters[i].chases=1; } sl_kills=0; plays=0; ((float*)(u[1]+0x60))[0]=250; ((float*)(u[2]+0x60))[0]=-200; *(int*)(u[0]+UFO_STATE_NOW)=UFO_DYING; jump_on(0); CHECK(!sl_kills); rogue.level[BUY_JUMP]=1; jump_on(0); CHECK(sl_kills==1&&plays==1&&!hunters[1].struck); hunters[0].struck=1; jump_on(0); CHECK(sl_kills==1);
    hunters[0].struck=0; ((float*)(u[2]+0x60))[0]=-400; ((float*)(u[1]+0x60))[0]=350; jump_on(0); CHECK(sl_kills==1); rogue.level[BUY_JUMP]=2; hunters[1].boss=1; hunters[1].lives=5; jump_on(0); CHECK(hunters[1].lives==4&&sl_kills==1); forget_enemies(); memset(rogue.level,0,sizeof rogue.level); rogue.on=0; }
    /* the basic blast: it curves to the nearest one ahead, poisons what it flies past, and flies faster */
    { static BYTE u[3][0x800]; static BYTE sh[0x400]; float*a=(float*)(sh+SHOT_AT),*w=(float*)(sh+SHOT_WAY),*v=(float*)(sh+SHOT_VELOCITY),*e; int t; rogue.on=1; memset(rogue.level,0,sizeof rogue.level); memset(hunters,0,sizeof hunters);
      #define BLAST do{ memset(sh,0,sizeof sh); w[2]=1; v[2]=400; *(float*)(sh+SHOT_SPEED)=400; *(float*)(sh+SHOT_RANGE)=1000; }while(0)
      #define FLY(s_) for(t=0;t<(int)((s_)*60);t++){ better_blast(sh,d); for(k=0;k<3;k++) a[k]+=v[k]*d; *(float*)(sh+SHOT_GONE)+=400*d; }
      for(i=0;i<3;i++){ memset(u[i],0,sizeof u[i]); hunters[i].ufo=u[i]; hunters[i].chases=1; hunters[i].half=5; } e=(float*)(u[0]+0x60); e[0]=100; e[2]=300; e=(float*)(u[1]+0x60); e[0]=-60; e[2]=600; e=(float*)(u[2]+0x60); e[2]=-90; sl_kills=0;
      BLAST; FLY(1); CHECK(!a[0]&&fabsf(a[2]-400)<1); rogue.level[BUY_CURVE]=3; BLAST; { float best=1e9f; for(n=0;n<60;n++){ FLY(1/60.f); best=fminf(best,apart(a,(float*)(u[0]+0x60))); CHECK(fabsf(sqrtf(dot(v,v))-400)<1); } printf("the blast passes at %.1f m\n",best); CHECK(best<8); }
      /* the first two steps only help near an enemy: this one is 18 degrees off */
      rogue.level[BUY_CURVE]=1; BLAST; FLY(.5f); CHECK(a[0]<=0); rogue.level[BUY_CURVE]=2; BLAST; FLY(.5f); CHECK(a[0]>5);
      { BYTE dot[2][0x40]={{0}}, *parts[2]={dot[0],dot[1]}; float *l=(float*)(dot[0]+DOT_LEFT); *(BYTE**)dot[0]=*(BYTE**)dot[1]=AT(DOT_TABLE); *(BYTE**)(dot[0]+DOT_OBJECT)=*(BYTE**)(dot[1]+DOT_OBJECT)=u[0]; *(BYTE***)(u[0]+0x20)=parts; *(unsigned*)(u[0]+0x24)=1;
        CHECK(!soft_blast()); rogue.level[BUY_CURVE]=3; CHECK(soft_blast()&&strstr(about(BUY_CURVE),"third")); { void*g=(void*)hurt_it; int kk; const char*by[3]={(char*)AT(BY_SHOT),(char*)AT(BY_BLAST),"dash"}; hurt_it=h_hurt; megaton_until=0; for(kk=0;kk<3;kk++){ h_much=0; CHECK(my_hurt(dot[0],NULL,NULL,1,0,by[kk])==1&&fabsf(h_much-(kk==2?1:2/3.f))<.001f); } megaton_until=GetTickCount()+5000; my_hurt(dot[0],NULL,NULL,1,0,by[1]); CHECK(h_much==1); megaton_until=0; rogue.level[BUY_CURVE]=2; my_hurt(dot[0],NULL,NULL,1,0,by[0]); CHECK(h_much==1); rogue.level[BUY_CURVE]=3; hurt_it=g; } *l=0;
        hunters[0].soft=0; for(n=k=0;k<9;k++) n+=soft_hit(0); CHECK(n==6); hunters[0].soft=0; *(BYTE***)(u[0]+0x20)=NULL; *(unsigned*)(u[0]+0x24)=0; }
      hunters[0].leaves=1; rogue.level[BUY_CURVE]=1; BLAST; FLY(1); CHECK(a[0]<-5); hunters[1].ufo=NULL; BLAST; FLY(1); CHECK(!a[0]); hunters[0].leaves=0; hunters[1].ufo=u[1];      /* never one behind it, or one that leaves */
      rogue.level[BUY_CURVE]=0; rogue.level[BUY_FAST]=2; BLAST; FLY(1); CHECK(fabsf(a[2]-800)<1&&*(float*)(sh+SHOT_RANGE)==2000); rogue.level[BUY_FAST]=0;
      rogue.level[BUY_POISON]=1; BLAST; FLY(2); CHECK(!hunters[0].doses&&!hunters[1].doses); rogue.level[BUY_POISON]=2; BLAST; FLY(2); CHECK(!hunters[0].doses&&hunters[1].doses==3&&!hunters[2].doses); run_poison(1,1); CHECK(!sl_kills); run_poison(1,1.1f); CHECK(sl_kills==1&&hunters[1].doses==2); hunters[1].boss=1; hunters[1].lives=5; run_poison(1,2.1f); run_poison(1,2.1f); run_poison(1,2.1f); CHECK(hunters[1].lives==3&&sl_kills==1&&!hunters[1].doses); run_poison(0,9); CHECK(sl_kills==1);
      forget_enemies(); memset(rogue.level,0,sizeof rogue.level); rogue.on=0; }
    /* cutting. An enemy of three objects: the first is crossed, one is above and one below */
    step_in=sl_in; step_out=sl_out; do_place_prop=sl_place; do_read_matrix=sl_mat; do_cut_model=sl_c; do_whole_model=sl_w; hot_look=scene;
    for(i=0;i<8;i++) for(k=0;k<3;k++) pts[i*3+k]=i>>k&1?4:-4; *(float**)(mod+0x1c)=pts; *(unsigned*)(mod+0x20)=8;
    { BYTE*s=inner; List op=lists_i[14],ou=lists_i[15]; int ot=GLOBAL(int,TYPE_UFO),otp=GLOBAL(int,TYPE_PIECE); GLOBAL(int,TYPE_UFO)=15; GLOBAL(int,TYPE_PIECE)=14; lists_i[14].items=sl_all; lists_i[15].items=all;
    for(round=0;round<11;round++){ float from=-.04f,to=.04f; int cut;
        memset(u,0,sizeof u); memset(kid,0,sizeof kid); memset(halves,0,sizeof halves); halves_going=0; memset(&slice,0,sizeof slice); sl_made=sl_whole=sl_cut=sl_removes=sl_kills=plays=fall_crashes=0; *(BYTE**)(pl+0x610)=s; pl[IN_SPACE]=0; cut_enemies=round!=1; rogue.on=round==2; lists_i[15].count=1; lists_i[14].count=0; want_spawn=0;
        *(BYTE**)(u[0]+0x110)=*(BYTE**)(kid[0]+0x110)=*(BYTE**)(kid[1]+0x110)=mod; *(BYTE**)(u[0]+FIRST_CHILD)=kid[0]; *(BYTE**)(kid[0]+NEXT_CHILD)=kid[1];
        { float h=300; ((float*)(u[0]+0x70))[1]=h; ((float*)(kid[0]+0x70))[1]=h+20; ((float*)(kid[1]+0x70))[1]=h-20; for(k=0;k<3;k++){ box[k]=k==1?h-24:-4; box[3+k]=k==1?h+24:4; } memcpy(u[0]+0x60,(float[3]){0,h,0},12); if(!*(int*)(u[0]+UFO_PLACE)) memcpy(u[0]+UFO_PLACE,(float[3]){0,h,0},12); eye[0]=0; eye[1]=round==6?h+23:h; eye[2]=-200; }
        ((float*)(pl+BEAM_END))[0]=0; ((float*)(pl+BEAM_END))[1]=300; ((float*)(pl+BEAM_END))[2]=round==3?-150:100; if(round>=9){ eye[2]=-540; ((float*)(pl+BEAM_END))[2]=round==9?-40:-60; }      /* a ray that ends in the open reaches further than one that something stops */
        if(round==7) pl[IN_SPACE]=1;
        for(n=0;n<60&&!sl_removes;n++){ float t=from+(to-from)*n/59; *(float*)(pl+BEAM_ON)=round==4?0:1; way[0]=round==5?0:t; way[1]=0; way[2]=1; if(round==5&&n==20) CHECK(slice_kill(u[0])&&!sl_kills); run_slice(pl,d); }
        cut=sl_removes; CHECK(cut==(round==0||round==5||round==6||round==8||round==9)); CHECK(sl_steps==0&&!sl_kills); if(!cut){ CHECK(!sl_made&&!halves_going); continue; }
        CHECK(halves_going&&halves[0].parts&&halves[1].parts&&strstr(message,"cut it in half")); if(round==0) CHECK(sl_cut==2&&sl_whole==2&&halves[0].parts==2&&halves[1].parts==2);
        lists_i[15].count=0; lists_i[14].count=sl_made; cut_enemies=round!=5;      /* turned off while they fall */
        if(round==8){ lists_i[14].count=0; run_slice(pl,d); CHECK(!halves[0].parts&&!halves[1].parts); run_slice(pl,d); CHECK(!halves_going&&!fall_crashes); continue; }
        for(n=0;n<1500&&halves_going;n++) run_slice(pl,d); CHECK(!halves_going&&fall_crashes==2&&n>120&&n<600&&plays>2&&!halves[0].parts&&!halves[1].parts&&sl_steps==0&&isfinite(sl_last[13])); }
    lists_i[14]=op; lists_i[15]=ou; GLOBAL(int,TYPE_UFO)=ot; GLOBAL(int,TYPE_PIECE)=otp; }
    /* the metal side lies in the plane or a little behind it, the glow along its edge */
    { Heap shell={0},hot={0},rim={0}; Corner c[3]; float up[3]={0,1,0}; unsigned t; memset(c,0,sizeof c); c[0].at[0]=-1; c[1].at[0]=1; c[2].at[1]=2; CHECK(put_side(&shell,c,up,1,1)&&shell.count>=3); CHECK(close_cut(&shell,1,up,1,1,4,0.5f,&hot,&rim)&&hot.count>=30&&rim.count>=12); for(t=0;t<hot.count;t++) CHECK(hot.corner[t].at[1]>0.999f&&hot.corner[t].at[1]<1.001f+4*HULL_DEEP); for(t=0;t<rim.count;t++) CHECK(fabsf(rim.corner[t].at[1]-1)<1e-3f&&(rim.corner[t].deep==0||rim.corner[t].deep==1)); { float g=grain_of(&shell,4); CHECK(g>=0.25f&&g<=2); } { static const float sq[4][4]={{0,0,10,0},{10,0,10,10},{10,10,0,10},{0,10,0,0}}; float ov[3]={1,0,0},u2[3]={0,0,1}; Heap d={0}; CHECK(put_decks(sq,4,ov,u2,up,5,2,1,&d)&&d.count==(11+6)*36); for(t=0;t<d.count;t++) CHECK(d.corner[t].at[0]>-0.01f&&d.corner[t].at[0]<10.1f&&d.corner[t].at[1]>5&&d.corner[t].at[1]<7.01f&&d.corner[t].at[2]>-0.01f&&d.corner[t].at[2]<10.1f); drop_heap(&d); CHECK(put_decks(sq,3,ov,u2,up,5,2,1,&d)); drop_heap(&d); } drop_heap(&shell); drop_heap(&hot); drop_heap(&rim); }
    /* two slabs that turn on top of each other push each other away */
    { int q,x,round,touched=0; float w[3],sp[2][3],deep,worst=0,first=0,power; for(round=0;round<4;round++){ memset(halves,0,sizeof halves); for(q=0;q<2;q++){ EnemyHalf*h=&halves[q]; h->parts=1; h->points=HALVES_POINTS; h->mass=round&1&&q?1e6f:1e7f; h->way[1]=q?-1:1; h->turn[0]=h->turn[5]=h->turn[10]=h->turn[15]=1; h->move[1]=q?52:-52; h->speed[1]=q?-20:0; h->swing[round&2?0:2]=q?0.4f:-0.1f; for(n=0;n<HALVES_POINTS;n++){ float t=n*6.2832f/32; h->point[n][0]=500*cosf(t); h->point[n][1]=n<32?-50:50; h->point[n][2]=500*sinf(t); } h->reach=502.5f; }
        for(n=0;n<400;n++){ for(q=0;q<2;q++){ EnemyHalf*h=&halves[q]; float ax[3],t[16],old[16],f=sqrtf(dot(h->swing,h->swing)); h->seconds+=d; for(x=0;x<3;x++) h->move[x]+=h->speed[x]*d; memcpy(ax,h->swing,12); if(make_unit(ax)){ turn_matrix(ax,f*d,t); memcpy(old,h->turn,64); times(old,t,h->turn); } } deep=halves_touch(&halves[0],&halves[1],w,sp); touched+=deep>0; bump_halves(); deep=halves_touch(&halves[0],&halves[1],w,sp); if(n>5&&deep>worst) worst=deep; for(power=0,q=0;q<2;q++){ EnemyHalf*h=&halves[q]; CHECK(isfinite(h->move[1])&&sqrtf(dot(h->swing,h->swing))<=HALVES_TURN*1.001f); power+=h->mass*(dot(h->speed,h->speed)+0.3f*h->reach*h->reach*dot(h->swing,h->swing)); } if(!n) first=power; CHECK(power<=first*1.02f); } printf("  halves %d: %.0f and %.0f high, power %.2f, touched %d, worst %.1f\n",round,halves[0].move[1],halves[1].move[1],power/first,touched,worst); } CHECK(touched>4&&worst<25);
        /* a huge one lies on the ground for a while, doesn't sink into it, and blows up */
        { float hh; int over=0; fall_crashes=0; plays=0; do_play=w_play; for(hh=0;hh<2;hh++){ EnemyHalf*h=&halves[0]; float at[4]={0},low=0; memset(halves,0,sizeof halves); fall_crashes=0; h->parts=1; h->points=HALVES_POINTS; h->mass=1e7f; h->turn[0]=h->turn[5]=h->turn[10]=h->turn[15]=1; for(n=0;n<HALVES_POINTS;n++){ float t=n*6.2832f/32; h->point[n][0]=500*cosf(t); h->point[n][1]=n<32?-50:50; h->point[n][2]=500*sinf(t); } h->reach=502.5f; h->move[1]=400; h->swing[0]=hh*0.1f; over=0;
            for(n=0;n<1500&&!over;n++){ float ax[3],t[16],old[16],f; h->seconds+=d; h->speed[1]-=HALVES_PULL*d; for(x=0;x<3;x++) h->move[x]+=h->speed[x]*d; memcpy(ax,h->swing,12); f=sqrtf(dot(ax,ax)); if(make_unit(ax)){ turn_matrix(ax,f*d,t); memcpy(old,h->turn,64); times(old,t,h->turn); } for(x=0;x<3;x++) at[x]=h->move[x]; over=lie_down(pl,h,at,d); if(h->landed>1){ float p[3]; for(x=0;x<HALVES_POINTS;x++){ turned(h,h->point[x],p); low=fminf(low,p[1]+h->move[1]); } } }
            CHECK(over&&fall_crashes>12&&fall_crashes<34&&low>-15-502.5f*HALVES_DIG&&low<-10&&h->landed>=HALVES_LIE&&sqrtf(dot(h->speed,h->speed))<20); printf("  lies: %d hits, low %.1f, high %.1f\n",fall_crashes,low,h->move[1]); } } memset(halves,0,sizeof halves); }
    { float b[6]={-1,-1,-1,1,1,1},f0[3]={0,0,-10},w[3]={0,0,1},side[3]={1,0,0},in[3]={0}; CHECK(meets_box(f0,w,b,0)==9&&meets_box(f0,side,b,0)<0&&meets_box(in,w,b,0)==0); w[2]=-1; CHECK(meets_box(f0,w,b,0)<0); }
    { Heap h={0}; float lo=9,hi=-9,o=0; unsigned t; CHECK(make_pit(&h,200)&&h.count>PIT_ROUND*60); for(t=0;t<h.count;t++){ float*p=h.corner[t].at; lo=fminf(lo,p[1]); hi=fmaxf(hi,p[1]); o=fmaxf(o,hypotf(p[0],p[2])); CHECK(fabsf(dot(h.corner[t].face,h.corner[t].face)-1)<0.01f); if(hypotf(p[0],p[2])<0.3f) CHECK(p[1]>0&&p[1]<0.1f); } CHECK(lo<0&&lo>-0.2f&&hi>0.9f&&hi<1.8f&&o>1.3f&&o<1.8f); free(h.corner); }
    CHECK(shake_of(300,70,0)>shake_of(300,70,2000)&&shake_of(300,70,0)>shake_of(20,70,0)&&shake_of(5000,900,0)<=SHAKE_MOST); { float*v=(float*)(pl+VIEW_SHAKES); memset(v,0,24); shake_view(pl,9); CHECK(v[0]<=SHAKE_MOST&&v[0]>0.01f&&((BYTE*)v)[0x14]); shake_view(NULL,1); memset(v,0,24); memset(pl+VIEW_SHAKES_TOO,0,24); }
    /* a crater comes, flattens what stands there, and is taken away in the end. A small thing makes none */
    { BYTE*one[1]={pit_piece}; List op=lists_i[14]; int otp=GLOBAL(int,TYPE_PIECE); float at[3]={0,30,0}; GLOBAL(int,TYPE_PIECE)=14; lists_i[14].items=one; lists_i[14].count=1; *(BYTE**)(pl+0x610)=inner; pit_there=1; pits_made=0; fall_crashes=0; memset(u[0],0,sizeof u[0]);
      do_play=w_play; land_hard(pl,u[0],at,5,50); CHECK(!pits_made); land_hard(pl,u[0],at,100,50); CHECK(pits_made==1&&pits[0].object==pit_piece); for(n=0;n<600;n++) run_pits(pl,d); CHECK(fall_crashes==pits[0].all&&fall_crashes==8); lists_i[14].count=0; run_pits(pl,d); CHECK(!pits[0].object); lists_i[14].count=0; land_hard(pl,u[0],at,100,50); run_pits(pl,d); CHECK(pits[0].object); lists_i[14].count=1; run_pits(pl,d); CHECK(pits[0].object); for(n=0;n<6000&&pits[0].object;n++) run_pits(pl,d); CHECK(!pits[0].object&&n>5500);
      lists_i[14]=op; GLOBAL(int,TYPE_PIECE)=otp; pit_there=0; memset(pits,0,sizeof pits); memset(pl+VIEW_SHAKES,0,24); memset(pl+VIEW_SHAKES_TOO,0,24); }
    do_kill=dk; do_remove=dr; do_place_prop=pp; do_crash=dc; do_buildings=db; do_height=game_height; do_play=play_effect; step_in=si; step_out=so; do_read_matrix=game_box; do_cut_model=cut_model; do_whole_model=whole_model; hot_look=NULL; halves_scene=NULL; memset(halves,0,sizeof halves); halves_going=0; memset(&slice,0,sizeof slice);
    cut_enemies=0; rogue.on=0; plays=0; GLOBAL(BYTE*,PLAYER)=oldp; GLOBAL(BYTE,FREE_MODE)=mode; memset(&score,0,sizeof score); message[0]=0; message_until=0; forget_enemies();
}
static void test_enemies(void)
{
    static BYTE pl[0x1000],u[4][0x800],ball[0x400],lists[0x800]; static BYTE*all[4]={u[0],u[1],u[2],u[3]}; int sp=speed,r0=reload[0],r1=reload[1],r2=reload[2],sh=shots,cp=cut_planets; BYTE*oldp=GLOBAL(BYTE*,PLAYER),*olde=GLOBAL(BYTE*,EARTH),*oldr=GLOBAL(BYTE*,RAY_LISTS),mode=GLOBAL(BYTE,FREE_MODE),vr=GLOBAL(BYTE*,GAME)[0x1880]; int oldt=GLOBAL(int,TYPE_UFO),i,n,k,wp=was_playing; List oi=lists_i[15]; void(*ss)(void*,const float*)=do_set_speed; DrawBeamFn db=do_draw_beam; float*at=(float*)(pl+0x194),*p,d=1/60.f;
    GLOBAL(BYTE*,PLAYER)=pl; GLOBAL(BYTE*,EARTH)=ball; GLOBAL(BYTE*,RAY_LISTS)=lists; GLOBAL(BYTE,FREE_MODE)=1; GLOBAL(BYTE*,GAME)[0x1880]=0; GLOBAL(int,TYPE_UFO)=15; lists_i[15].items=all; lists_i[15].count=0; *(BYTE**)(pl+0x610)=inner; *(BYTE**)(pl+NEAR_PLANET)=ball; *(void**)(pl+RAY_LOOK)=ball; was_playing=1; breaking_until=0; want_spawn=0; at[1]=300;
    do_kill=w_kill; do_move=w_move; do_height=fall_height; do_set_speed=w_speed; do_draw_beam=w_ray; do_shine=w_shine; do_play=w_play; rogue.on=1; arena.there=1; start_wave(9); waves.harder=1; forget_enemies(); health.left=1e9f; run_enemies(pl,d);
    for(i=0;i<4;i++) for(k=0;k<3;k++){ *(float*)(u[i]+BOX+k*4)=-5; *(float*)(u[i]+BOX+12+k*4)=5; }
    CHECK(!want_spawn&&waves.to_come==11&&wave_size(1)==3&&wave_size(99)==30&&wave_at_once(1)==2&&wave_at_once(99)==10&&wave_speed(1)==140&&wave_speed(99)==500);
    for(n=0;n<300&&!want_spawn;n++) run_enemies(pl,d); CHECK(want_spawn==1&&next_kind>=0&&n>200&&n<260&&enemies_left()==11);
    /* one that rams */
    want_spawn=0; before_spawn(5); next_kind=-1; lists_i[15].count=1; p=(float*)(u[0]+0x60); p[0]=1000; p[1]=5; run_enemies(pl,d); CHECK(hunters[0].ufo==u[0]&&hunters[0].chases&&!hunters[0].laser); w_kills=w_knocks=w_moves=w_plays=0; *charge_of(pl)=2; CHECK(waves.to_come==10&&waves.alive==1); waves.wait=1e9f;
    for(n=0;n<3000&&!w_kills;n++) run_enemies(pl,d); CHECK(w_kills==1&&w_knocks==1&&w_plays==1&&w_moves>60&&n>90&&n<900&&!hunters[0].ufo&&*charge_of(pl)==0&&w_way[0]<0&&w_way[1]>0&&strstr(message,"rammed")&&strstr(message,"charge")); { float s=sqrtf(dot(w_way,w_way)); CHECK(s>4&&s<6.5f); }
    /* the game's own moves don't take one away that's after him, and all others go through as they are */
    { void*mg=move_go; float there[3]={5,6,7},turn[4]={0,0,0,1}; move_go=mv_stub; move_it=(void*)game_moves; hunters[3].ufo=u[2]; hunters[3].steered=1; hunters[3].place[0]=50; my_move_object(u[2],there,turn); CHECK(mv_this==u[2]&&mv_place==hunters[3].place&&mv_turn==turn&&hunters[3].pulled==1); my_move_object(u[1],there,turn); CHECK(mv_this==u[1]&&mv_place==there); *(int*)(u[2]+UFO_STATE_NOW)=8; my_move_object(u[2],there,turn); CHECK(mv_place==there); *(int*)(u[2]+UFO_STATE_NOW)=0; hunters[3].steered=0; my_move_object(u[2],there,turn); CHECK(mv_place==there); memset(&hunters[3],0,sizeof hunters[3]); move_go=mg; }
    /* those after him don't touch the city, others do */
    { static BYTE part[0x100]; AttackFn ra[COUNT(attack_tables)]; memcpy(ra,real_attacks,sizeof ra); for(i=0;i<COUNT(attack_tables);i++) real_attacks[i]=w_attack; *(BYTE**)(part+4)=u[2]; *(int*)(u[2]+UFO_STATE_NOW)=1; hunters[2].ufo=u[2]; hunters[2].chases=1; w_attacks=0; for(i=0;i<COUNT(attack_tables);i++){ *(BYTE**)part=AT(attack_tables[i]); CHECK(my_attack(part,.5f)==0); } CHECK(!w_attacks); hunters[2].chases=0; CHECK(my_attack(part,.5f)==7); hunters[2].ufo=u[1]; hunters[2].chases=1; CHECK(my_attack(part,.5f)==7&&w_attacks==2); *(int*)(u[2]+UFO_STATE_NOW)=0; memset(&hunters[2],0,sizeof hunters[2]); memcpy(real_attacks,ra,sizeof ra); }
    /* one that fires: aims first, then hits someone who stays, and stays away from him */
    memset(u[1]+0x60,0,12); p=(float*)(u[1]+0x60); p[0]=400; p[1]=300; before_spawn(LASER_KIND); lists_i[15].count=2; run_enemies(pl,d); CHECK(hunters[0].ufo==u[1]&&hunters[0].laser&&hunters[0].chases); w_knocks=w_kills=w_rays=0; for(n=0;n<3000&&!hunters[0].on;n++) run_enemies(pl,d); CHECK(n>150&&n<220); draw_lasers(pl); CHECK(w_rays==1&&w_wide<.2f&&w_shines==1); health.left=100; for(n=0;n<3000&&hunters[0].on;n++){ run_enemies(pl,d); if(n==75) { w_rays=0; draw_lasers(pl); if(hunters[0].on) CHECK(w_rays==2&&w_wide>.3f); } } CHECK(n>295&&n<315&&!w_kills&&!w_knocks&&strstr(message,"laser")&&health.left>35&&health.left<45); health.left=20; for(n=0;n<3000&&!health.beaten;n++) run_enemies(pl,d); CHECK(health.left==0&&waves.number==1&&strstr(banner.big,"BEAT")&&strstr(banner.small,"wave 9")&&n>300&&n<450); start_wave(9); waves.harder=1; waves.wait=1e9f; health.beaten=0; health.left=1e9f; run_enemies(pl,d); hunters[0].leaves=0; for(n=0;n<1200;n++) run_enemies(pl,d); CHECK(p[0]>200&&p[0]<260&&!w_kills&&fabsf(fall_height(p)-LASER_STANDS)<1); { float y=p[1],x=p[0]; at[1]=2000; for(n=0;n<120;n++) run_enemies(pl,d); CHECK(fabsf(p[1]-y)<1); at[1]=300; at[0]=-2000; for(n=0;n<60;n++) run_enemies(pl,d); CHECK(x-p[0]>50&&x-p[0]<LASER_HURRIES+5&&fabsf(p[1]-y)<1); at[0]=0; }
    /* he gets away from the ray when he flies off sideways */
    hunters[0].on=0; hunters[0].time=0; w_knocks=0; health.left=100; for(n=0;n<3000&&!hunters[0].on;n++) run_enemies(pl,d); for(n=0;n<140;n++){ at[2]+=2; run_enemies(pl,d); } CHECK(health.left==100&&hunters[0].on); at[2]=0; health.left=1e9f;
    /* a hit that doesn't kill it: the game has it for a moment, and then it comes after him again from where it is */
    *(int*)(u[1]+UFO_STATE_NOW)=10; w_moves=0; for(n=0;n<30;n++) run_enemies(pl,d); CHECK(hunters[0].ufo==u[1]&&!w_moves&&!hunters[0].steered); p[0]=700; *(int*)(u[1]+UFO_STATE_NOW)=0; for(n=0;n<60;n++) run_enemies(pl,d); CHECK(hunters[0].ufo==u[1]&&hunters[0].steered&&w_moves==60&&p[0]<695&&p[0]>600);
    /* dead, gone, or he goes through it */
    *(int*)(u[1]+UFO_STATE_NOW)=8; run_enemies(pl,d); CHECK(!hunters[0].ufo); p=(float*)(u[2]+0x60); p[0]=14; p[1]=300; before_spawn(5); lists_i[15].count=3; w_kills=w_knocks=0; run_enemies(pl,d); CHECK(hunters[0].ufo==u[2]); hunters[0].age=2; at[0]+=8; run_enemies(pl,d); CHECK(w_kills==1&&!w_knocks); at[0]=0;
    /* one he made himself fires, but isn't moved */
    { float was[3], under[3]={300,185,0}; memcpy(was,at,12); memset(hunters,0,sizeof hunters); at[0]=at[2]=0; at[1]=4000; hunters[0].laser=1; hunters[0].time=9; run_laser(pl,0,under,.01f); CHECK(hunters[0].on); under[0]=1000; hunters[0].on=0; hunters[0].time=9; run_laser(pl,0,under,.01f); CHECK(!hunters[0].on); memset(hunters,0,sizeof hunters); memcpy(at,was,12); }     /* high above it isn't safe */
    { int e=enemy; enemy=LASER_KIND; p=(float*)(u[3]+0x60); p[0]=100; p[1]=300; before_spawn(-1); lists_i[15].count=4; run_enemies(pl,d); CHECK(hunters[0].ufo==u[3]&&!hunters[0].chases&&hunters[0].laser); w_moves=0; health.left=100; for(n=0;n<600&&health.left==100;n++) run_enemies(pl,d); CHECK(health.left<100&&!w_moves); health.left=1e9f; enemy=1; memset(hunters,0,sizeof hunters); before_spawn(-1); CHECK(spawned.kind==-1); enemy=e; }
    /* when they lose him they fly off and are gone */
    /* one that shoots */
    { int hit=0,away0=0; memset(hunters,0,sizeof hunters); lists_i[15].count=0; *(int*)(u[0]+UFO_STATE_NOW)=0; p=(float*)(u[0]+0x60); p[0]=1500; p[1]=300; p[2]=0; at[0]=at[2]=0; at[1]=300; health.left=100; waves.wait=1e9f; before_spawn(SHOOTER_KIND); lists_i[15].count=1; w_kills=w_knocks=0; run_enemies(pl,d); CHECK(hunters[0].ufo==u[0]&&hunters[0].shoots&&!hunters[0].laser&&hunters[0].chases);
      for(n=0;n<1200&&health.left==100;n++) run_enemies(pl,d); CHECK(n>200&&n<900&&health.left>92&&health.left<94&&strstr(message,"shot")&&!w_knocks); for(n=0;n<20;n++) run_enemies(pl,d); for(k=0,i=0;i<COUNT(bolts);i++) k+=bolts[i].left>0; w_rays=w_shines=0; draw_lasers(pl); CHECK(w_rays==2*k&&w_shines>=k);
      health.left=1e6f; for(n=0;n<600;n++) run_enemies(pl,d); hit=(int)((1e6f-health.left)/BOLT_HURTS+.5f); CHECK(hit>=10&&hit<=18); CHECK(apart(p,at)>BOLT_NEAR&&apart(p,at)<BOLT_FAR+60&&!w_kills&&!w_knocks);
      /* flying sideways gets him out of the way, and it backs off when he comes close */
      health.left=1e6f; memset(bolts,0,sizeof bolts); hunters[0].time=hunters[0].burst=0; for(n=0;n<600;n++){ at[2]+=(n/40%2?-1:1)*3; run_enemies(pl,d); } hit=(int)((1e6f-health.left)/BOLT_HURTS+.5f); CHECK(hit<=4);
      at[2]=0; at[0]=p[0]-120; at[1]=p[1]; run_enemies(pl,d); away0=(int)apart(p,at); for(n=0;n<120;n++) run_enemies(pl,d); CHECK(apart(p,at)>away0+50&&!w_knocks);
      /* it turns after him a little: a step aside at the last moment doesn't help, flying on does, and it doesn't come back */
      { int when,hits[3]; float went=0; for(k=0;k<3;k++){ float a[3]={0,0,0},b[3]; memset(bolts,0,sizeof bolts); health.left=100; bolts[0].left=2; bolts[0].place[0]=-600; bolts[0].speed[0]=BOLT_SPEED; when=k==0?36:0; for(n=0;n<118;n++){ memcpy(b,a,12); if(k<2&&n>=when) b[2]+=(k?200:50)*d; if(k==2&&n==0) bolts[0].place[2]=100; run_bolts(a,b,d); memcpy(a,b,12); } hits[k]=health.left<100; if(k==1) went=bolts[0].speed[0]; } CHECK(hits[0]&&!hits[1]&&!hits[2]&&went>600); }
      /* a shot can't jump over him, and none are left after a trip or a new run */
      { float a[3]={0,0,0},b[3]={0,0,40}; memset(bolts,0,sizeof bolts); health.left=100; bolts[0].left=1; bolts[0].place[0]=-9; bolts[0].place[2]=20; bolts[0].speed[0]=BOLT_SPEED; bolts[0].place[2]=17; run_bolts(a,b,d); CHECK(health.left==93&&bolts[0].left==0); bolts[0].left=1; bolts[0].place[0]=-9; bolts[0].place[2]=70; run_bolts(b,b,d); CHECK(health.left==93&&bolts[0].left>0); pl[IN_SPACE]=1; waves.away=9; run_enemies(pl,d); CHECK(bolts[0].left==0); pl[IN_SPACE]=0; bolts[0].left=1; forget_enemies(); CHECK(bolts[0].left==0); }
      at[0]=at[2]=0; at[1]=300; run_enemies(pl,d); memset(hunters,0,sizeof hunters); lists_i[15].count=0; health.left=1e9f; run_enemies(pl,d); }
    test_waves(pl,&lists_i[15],all,d);
    { do_remove=w_remove; w_removed=0; *(int*)(u[0]+UFO_STATE_NOW)=0; p=(float*)(u[0]+0x60); p[0]=3000; p[1]=300; lists_i[15].count=0; memset(hunters,0,sizeof hunters); before_spawn(5); lists_i[15].count=1; for(n=0;n<90;n++) run_enemies(pl,d); CHECK(hunters[0].ufo==u[0]&&hunters[0].steered); waves.shop=1; for(n=0;n<1000&&hunters[0].ufo;n++) run_enemies(pl,d); CHECK(w_removed==1&&n>400&&n<520&&p[1]>1500); waves.shop=0; do_remove=game_remove; lists_i[15].count=0; run_enemies(pl,d); }
    /* health: a hit takes some, it grows back after a while, and when it's empty they win and leave */
    { static const float from[3]={-9,0,0}; CHECK(HEALTH_FULL==100); memset(hunters,0,sizeof hunters); lists_i[15].count=0; health.left=100; knock(pl,from,5,25,"An enemy rammed you!"); CHECK(health.left==75&&strstr(message,"rammed")); for(n=0;n<300;n++) run_enemies(pl,d); CHECK(health.left==75); for(n=0;n<240;n++) run_enemies(pl,d); CHECK(health.left==100); for(n=0;n<3;n++) knock(pl,from,5,25,"x"); CHECK(health.left==25&&waves.number==9); knock(pl,from,5,25,"x"); CHECK(health.left==0&&waves.number==1&&waves.wait==9); run_enemies(pl,d); CHECK(flashed>.9f); knock(pl,from,5,25,"x"); CHECK(health.beaten>0&&health.left==0); for(n=0;n<120;n++) run_enemies(pl,d); CHECK(health.left==100&&flashed==0&&!health.beaten); test_hud(); rogue.on=1; want_spawn=0; run_enemies(pl,d); }
    /* it calms down, nothing happens in space, and off is off */
    memset(hunters,0,sizeof hunters); CHECK(!arena.there&&arena.wait==4); waves.wait=0; want_spawn=0; run_enemies(pl,d); CHECK(!want_spawn); arena.there=1; start_wave(2); CHECK(strstr(banner.small,"4 enemies in ")); waves.wait=0; lists_i[15].count=0; pl[IN_SPACE]=1; waves.away=0; run_enemies(pl,d); CHECK(!want_spawn); pl[IN_SPACE]=0; run_enemies(pl,d); CHECK(want_spawn==1); want_spawn=0; next_kind=-1;
    /* one that's left behind on a trip comes again; the last one gone is the end of the wave */
    before_spawn(5); lists_i[15].count=1; p=(float*)(u[0]+0x60); p[0]=2000; run_enemies(pl,d); CHECK(waves.to_come==3&&waves.alive==1); lists_i[15].count=0; run_enemies(pl,d); CHECK(waves.to_come==4&&!waves.alive); memset(&score,0,sizeof score); waves.to_come=0; waves.wait=0; want_spawn=0; spawned.kind=-1; run_enemies(pl,d); CHECK(waves.shop&&score.points==300&&!want_spawn); for(n=0;n<500;n++) run_enemies(pl,d); CHECK(waves.shop&&score.points==300&&!want_spawn);
    { int a,b,k,t,wins=0,ro=rogue.on; void (*rem)(BYTE*,BYTE*)=do_remove; rogue.on=0; do_remove=w_remove; memset(&waves,0,sizeof waves); forget_enemies(); at[0]=at[2]=0; at[1]=300; ((float*)(pl+LOOKS_AT))[0]=1; ((float*)(pl+LOOKS_AT))[1]=((float*)(pl+LOOKS_AT))[2]=0; health.left=100;
      for(a=0;a<COUNT(war_kinds);a++){ BYTE*here[4]; int count=0; b=(a+5)%COUNT(war_kinds); forget_enemies(); lists_i[15].count=0; want_spawn=0; war_team[0]=a; war_team[1]=b; war_size=0; unseen=0; start_war(pl); CHECK(war.on&&unseen&&fighters[fighter_of(war_kinds[a])].kind==war_kinds[a]);
        for(t=0;t<60*90&&war.on;t++){ if(want_spawn){ CHECK(war.next&&next_kind==war_kinds[war_team[war.next-1]]); want_spawn=0; before_spawn(next_kind); next_kind=-1; memset(u[count]+0x60,0,12); *(int*)(u[count]+UFO_STATE_NOW)=0; here[count]=u[count]; lists_i[15].count=++count; } run_enemies(pl,d); for(k=0;k<count;k++) CHECK(fabsf(((float*)(here[k]+0x60))[0])<9000); if(t%50==0){ draw_lasers(pl); show_hud(1); } }
        CHECK(count==2&&!war.on&&war.over>0&&health.left==100&&(strstr(banner.big,"TEAM WINS")||strstr(banner.big,"NOBODY"))); wins+=!!strstr(banner.big,"TEAM WINS"); if(war.on) printf("war %d %d goes on\n",a,b); for(t=0;t<60*16;t++) run_enemies(pl,d); CHECK(!war.on&&!(war.over>0)&&!unseen); for(k=0;k<COUNT(hunters);k++) CHECK(!hunters[k].ufo); }
      printf("wars: %d of %d had a winner\n",wins,COUNT(war_kinds)); CHECK(wins>COUNT(war_kinds)/2);
      forget_enemies(); start_war(pl); unseen=0; memset(&hunters[0],0,sizeof hunters[0]); lists_i[15].count=1; memset(u[0]+0x60,0,12); *(int*)(u[0]+UFO_STATE_NOW)=0; hunters[0].ufo=u[0]; hunters[0].chases=1; hunters[0].team=1; hunters[0].kind=5; hunters[0].foe=-1; war.to_come[0]=war.to_come[1]=9; war.wait=1e9f; war.begun=1; for(t=0;t<900&&health.left==100;t++) run_enemies(pl,d); CHECK(health.left==80); stop_war("test"); CHECK(!war.on&&hunters[0].leaves>0); for(t=0;t<600;t++) run_enemies(pl,d); CHECK(!hunters[0].ufo&&!want_spawn);
      if(getenv("WARS")){ static float won[COUNT(war_kinds)][COUNT(war_kinds)]; int rounds=atoi(getenv("WARS")),n,c; float secs=0; static BYTE sim[24][0x800]; static BYTE*simp[24]; BYTE**olda=(BYTE**)lists_i[15].items; for(n=0;n<24;n++) simp[n]=sim[n]; lists_i[15].items=(void*)simp;       /* how strong each kind is, not a test */
        for(a=0;a<COUNT(war_kinds);a++) for(b=a+1;b<COUNT(war_kinds);b++) for(n=0;n<rounds;n++){ forget_enemies(); lists_i[15].count=0; want_spawn=0; war_team[0]=n&1?b:a; war_team[1]=n&1?a:b; war_size=1; start_war(pl); for(t=0;t<60*120&&war.on;t++){ if(want_spawn){ want_spawn=0; before_spawn(next_kind); next_kind=-1; c=lists_i[15].count++; memset(sim[c]+0x60,0,12); *(int*)(sim[c]+UFO_STATE_NOW)=0; } run_enemies(pl,d); } secs+=t/60.f; if(strstr(banner.big,"RED")||strstr(banner.big,"BLUE")){ c=!!strstr(banner.big,"BLUE")^(n&1); won[c?b:a][c?a:b]++; } }
        for(a=0;a<COUNT(war_kinds);a++){ float all_=0; for(b=0;b<COUNT(war_kinds);b++) all_+=won[a][b]; printf("SIM %-14s %3.0f%% ",enemies[war_kinds[a]].name,all_*100/rounds/(COUNT(war_kinds)-1)); for(b=0;b<COUNT(war_kinds);b++) printf("%4.0f",won[a][b]*100/rounds); printf("\n"); } printf("SIM %.0f s on average\n",secs/rounds/136); lists_i[15].items=(void*)olda; lists_i[15].count=0; }
      { static BYTE sim[40][0x800]; static BYTE*simp[40]; BYTE**olda=(BYTE**)lists_i[15].items; int c,n,made[2],shells,lasers,allshells=0,redwins=0; void*crash=(void*)do_crash; do_crash=no_crash; do_cut_enemy=fake_ship_cut; ship_cuts=ship_cut_bad=0; for(n=0;n<40;n++) simp[n]=sim[n]; lists_i[15].items=(void*)simp; war_team[0]=1; war_team[1]=2; war_size=1; war_launches=2; unseen=0;
        for(n=0;n<9;n++){ war_ships=1+n%3; forget_enemies(); lists_i[15].count=0; want_spawn=0; start_war(pl); made[0]=made[1]=shells=lasers=0; CHECK(war.to_launch[0]==(n%3!=1?5:0)&&war.to_launch[1]==(n%3!=0?5:0));
          for(t=0;t<60*240&&war.on;t++){ if(want_spawn){ want_spawn=0; made[war.next-1]++; before_spawn(next_kind); next_kind=-1; c=lists_i[15].count++; if(c>=39){ CHECK(0); break; } memset(sim[c],0,0x800); p=(float*)(sim[c]+BOX); if(spawned.kind==SHIP_KIND){ p[0]=p[2]=-800; p[1]=-300; p[3]=p[5]=800; p[4]=300; } else { p[0]=p[1]=p[2]=-10; p[3]=p[4]=p[5]=10; } }
            run_enemies(pl,d); run_ship_cut(pl); if(t%20==0){ draw_lasers(pl); show_hud(1); } for(k=0;k<COUNT(bolts);k++) shells+=bolts[k].left>SHELL_LASTS-.01f&&bolts[k].blast>0; for(k=0;k<COUNT(hunters);k++) for(i=0;i<SHIP_LASERS;i++) lasers+=ships[k].gun[i].firing>0; for(k=0;k<COUNT(hunters);k++) if(hunters[k].ufo) CHECK(fabsf(hunters[k].place[0])<20000&&fabsf(hunters[k].place[1])<20000); }
          printf("SHIP war for %d: %s, %.0f s, made %d and %d, %d shells, lasers on %.0f s\n",war_ships,banner.big,t/60.f,made[0],made[1],shells,lasers/60.f); CHECK(!war.on&&lasers>60&&made[0]<=(n%3!=1?9:3)&&made[1]<=(n%3!=0?9:3)&&made[n%3==1]>4&&health.left==100); allshells+=shells; redwins+=n%3==0&&strstr(banner.big,"RED"); for(t=0;t<60*16;t++) run_enemies(pl,d); for(k=0;k<COUNT(hunters);k++) CHECK(!hunters[k].ufo); }
        { int (*oldh)(const float*,unsigned*,int)=do_buildings; int round; for(round=0;round<2;round++){ do_buildings=round?raid_houses:no_houses; do_slice_city=count_slice; slices_seen=0;
        { int e=enemy,j,crashes0,launched=0,shot=0,cut=0; war_ships=0; forget_enemies(); lists_i[15].count=0; memset(sim[0],0,0x800); p=(float*)(sim[0]+BOX); p[0]=p[2]=-500; p[1]=-200; p[3]=p[5]=500; p[4]=200; p=(float*)(sim[0]+0x60); p[1]=700; p=(float*)(sim[0]+0x70); p[0]=p[5]=p[10]=1;
          enemy=SHIP_KIND; tweaked=0; before_spawn(-1); CHECK(spawned.kind==-1); tweaked=1; before_spawn(-1); CHECK(spawned.kind==RAID_KIND); lists_i[15].count=1; crashes0=city_hits; j=score.points;
          for(t=0;t<60*60;t++){ if(want_spawn){ want_spawn=0; launched++; CHECK(next_raider==0&&next_kind>=0); before_spawn(next_kind); CHECK(spawned.kind==RAIDER_KIND); next_kind=-1; c=lists_i[15].count++; memset(sim[c],0,0x800); } run_enemies(pl,d); if(t==0){ do_hum=fake_hum; do_move_hum=fake_move_hum; hum_on=hum_most=hum_starts=hum_rays=hum_bad=0; } run_ship_sounds(pl); if(t%20==0) draw_lasers(pl); for(k=0;k<COUNT(bolts);k++) shot+=bolts[k].left>SHELL_LASTS-.01f&&bolts[k].team==RAID_TEAM; for(k=0;k<SHIP_LASERS;k++) cut+=ships[0].gun[k].firing>0; }
          for(k=n=0;k<COUNT(hunters);k++) n+=!!hunters[k].ufo; printf("RAID: %d launched, %d shells, lasers on %.0f s, %d hits on the city\n",launched,shot,cut/60.f,city_hits-crashes0); printf("HUMS: %d started, %d of rays, at most %d at once\n",hum_starts,hum_rays,hum_most); CHECK(hum_starts>60&&hum_rays>40&&hum_starts-hum_rays>10&&hum_most<=5&&hum_on<=5&&!hum_bad); hum_dead=1; run_ship_sounds(pl); hum_dead=0; hunters[0].kind=5; run_ship_sounds(pl); CHECK(hum_on==0); k=hum_starts; run_ship_sounds(pl); CHECK(hum_starts==k); hunters[0].kind=SHIP_KIND; do_hum=game_hum; do_move_hum=game_move_hum; memset(hums,0,sizeof hums); CHECK(launched==5&&shot>15&&cut>1500&&(round?slices_seen>50:slices_seen==0&&city_hits-crashes0>200)&&n==1&&health.left==100&&score.points==j); enemy=e; forget_enemies(); lists_i[15].count=0; }
        printf("SLICES: %d\n",slices_seen); }
          { float gun[3]={0,700,0},x[3]={300,60,-38},y[3]={300,60,38}; slices_seen=0; CHECK(slice_city(gun,x,y)&&slices_seen==1); CHECK(fabsf(dot(slice_plane,gun)+slice_plane[3])<.1f&&fabsf(dot(slice_plane,x)+slice_plane[3])<.1f&&fabsf(dot(slice_plane,y)+slice_plane[3])<.1f&&slice_plane[1]>0); CHECK(!slice_city(gun,x,x)&&slices_seen==1); do_buildings=raid_houses; x[1]=0; CHECK(slice_height(x)==95*.6f); do_buildings=no_houses; CHECK(slice_height(x)==0);
            { float m[3]={12,50,-9},sd[3]={1,0,0}; do_buildings=square_house; CHECK(fabsf(slice_middle(m,sd)-20)<8&&fabsf(m[0])<6&&fabsf(m[2])<6); do_buildings=no_houses; CHECK(slice_middle(m,sd)==0); }
            memset(ship_hits,0,sizeof ship_hits); ship_hit(slice_ball); CHECK(worm_did_it(slice_ball)); slice_ball[0]+=300; CHECK(!worm_did_it(slice_ball)); memset(ship_hits,0,sizeof ship_hits); }
          do_buildings=oldh; do_slice_city=game_slice_city; }
        printf("SHIP CUTS: %d in 9 wars\n",ship_cuts); CHECK(ship_cuts>4&&!ship_cut_bad&&!ship_cut.ufo); { int was=ship_cuts; float hp; memset(hunters,0,sizeof hunters); lists_i[15].count=2; memset(sim[1],0,0x800); hunters[3].ufo=sim[1]; hunters[3].kind=5; hunters[3].team=2; hunters[3].hp=hp=90; cut_works=1; ship_cut.ufo=sim[1]; ship_cut.by=1; ship_cut.way[0]=9; ship_cut.way[1]=-2; run_ship_cut(pl); CHECK(ship_cuts==was+1&&!hunters[3].ufo&&!ship_cut.ufo&&hp==90); ship_cut.ufo=sim[1]; run_ship_cut(pl); CHECK(ship_cuts==was+1); cut_works=0; memset(hunters,0,sizeof hunters); lists_i[15].count=0; } CHECK(redwins>1&&allshells>8);
        if(getenv("SHIPS")){ static const int sizes[]={2,3,4}; for(b=0;b<3;b++){ int won=0,rounds=0; float secs=0; for(a=0;a<COUNT(war_kinds);a++) for(n=0;n<3;n++){ war_ships=1; war_size=sizes[b]; war_team[0]=a; war_team[1]=(a+n*5+3)%COUNT(war_kinds); forget_enemies(); lists_i[15].count=0; want_spawn=0; start_war(pl);
          for(t=0;t<60*300&&war.on;t++){ if(spawned.kind<0) for(c=0;c<(int)lists_i[15].count;c++){ for(k=0;k<COUNT(hunters)&&hunters[k].ufo!=simp[c];k++){} if(k==COUNT(hunters)){ BYTE*gone=simp[c]; simp[c]=simp[--lists_i[15].count]; simp[lists_i[15].count]=gone; c--; } } if(want_spawn){ want_spawn=0; before_spawn(next_kind); next_kind=-1; c=lists_i[15].count++; memset(simp[c],0,0x800); p=(float*)(simp[c]+BOX); if(spawned.kind==SHIP_KIND){ p[0]=p[2]=-800; p[1]=-300; p[3]=p[5]=800; p[4]=300; } else { p[0]=p[1]=p[2]=-10; p[3]=p[4]=p[5]=10; } } run_enemies(pl,d); run_ship_cut(pl); }
          rounds++; secs+=t/60.f; won+=!!strstr(banner.big,"RED"); } printf("SHIPS %d each, +5 and a Mothership for red: red won %d of %d, %.0f s\n",war_sizes[war_size],won,rounds,secs/rounds); } }
        do_cut_enemy=cut_enemy; do_crash=(void*)crash; war_ships=0; war_launches=2; lists_i[15].items=(void*)olda; lists_i[15].count=0; }
      do_remove=rem; forget_enemies(); lists_i[15].count=0; war_team[0]=1; war_team[1]=2; war_size=2; unseen=0; at[0]=at[2]=0; at[1]=300; rogue.on=ro; }
    rogue.on=0; memset(&waves,0,sizeof waves); run_enemies(pl,d); for(n=0;n<500;n++) run_enemies(pl,d); CHECK(!want_spawn&&!waves.number); speed=sp; reload[0]=r0; reload[1]=r1; reload[2]=r2; shots=sh; cut_planets=cp; memset(&score,0,sizeof score); banner.until=0;
    /* the city of a run, and the wall around it */
    { City list[3]={{0}},*oc=GLOBAL(City*,CITIES); unsigned on=GLOBAL(unsigned,CITIES+4); int c,seen=0; list[0].name="paris"; list[1].name="nowhere"; list[2].name="tokyo"; list[0].people=2100000; list[2].people=9000000; CHECK(city_width(9000000)==25000&&city_width(2100000)==19000&&city_width(600000)==10000&&city_width(100)==5000); GLOBAL(City*,CITIES)=list; GLOBAL(unsigned,CITIES+4)=3; rogue.on=1; health.beaten=0; arena.city=-1; pick_arena(0); for(n=0;n<20;n++){ c=arena.city; CHECK(!strcmp(arenas[c].name,"paris")||!strcmp(arenas[c].name,"tokyo")); pick_arena(0); CHECK(arena.city!=c); }
      start_wave(1); banner.until=0; want_city[0]=0; memset(at,0,12); for(n=0;n<200&&!want_city[0];n++) run_wall(pl,d); CHECK(n>55&&n<65&&!strcmp(want_city,arenas[arena.city].name)&&!banner.until); want_city[0]=0; run_wall(pl,d); CHECK(!want_city[0]); arrive(); CHECK(arena.there&&banner.until&&strstr(banner.small,arenas[arena.city].shown));
      { static const int towns[]={100,600000,2100000,9000000}; for(c=0;c<4;c++){ float w,h; size_wall(towns[c]); w=arena.wide; h=arena.high; CHECK(w==city_width(towns[c])/2&&h==(w<5000?w:5000)&&wall_count>30&&wall_count<COUNT(wall_rows)); arena.grace=2; arena.told=0; at[1]=300; at[2]=0;
        at[0]=w+500; run_wall(pl,d); CHECK(at[0]==w+500); for(n=0;n<130;n++) run_wall(pl,d); CHECK(fabsf(wall_distance(at)-(w-WALL_STOPS))<2&&at[0]>w-WALL_STOPS-40&&strstr(message,"edge of")); at[0]=at[2]=0; at[1]=h+300; run_wall(pl,d); CHECK(fabsf(at[1]-h*(w-WALL_STOPS)/w)<1&&*(float*)(pl+0x370)==at[1]); at[0]=w*.7f; at[1]=h*.7f; at[2]=w*.3f; run_wall(pl,d); CHECK(fabsf(wall_distance(at)-(w-WALL_STOPS))<2&&fabsf(at[0]/w-at[1]/h)<.001f);
        for(i=0;i<5;i++){ float a=i==3?1.55f:i==4?.8f:i*.03f+.01f; on_wall(a,i*1.3f,at); at[0]*=.998f; at[1]*=.998f; at[2]*=.998f; w_rays=0; draw_wall(pl); printf("  town %d, wall spot %d: %d lines\n",c,i,w_rays); CHECK(w_rays>50&&w_rays<300); }
        at[0]=w*.7f; at[1]=300; at[2]=0; w_rays=0; draw_wall(pl); CHECK(!w_rays);
        for(i=0;i+1<wall_count;i++){ float a[3],b[3]; on_wall(wall_row(i),.2f,a); on_wall(wall_row(i+1),.2f,b); if(!(fabsf(apart(a,b)-80)<8)) { printf("row %d is %.0f high\n",i,apart(a,b)); CHECK(0); break; } } } at[0]=at[2]=0; at[1]=300; }
      pl[IN_SPACE]=1; for(n=0;n<200&&arena.there;n++) run_wall(pl,d); CHECK(n>80&&n<100); pl[IN_SPACE]=0; for(n=0;n<200&&!want_city[0];n++) run_wall(pl,d); CHECK(want_city[0]&&n<70); stop_run(); CHECK(!want_city[0]&&!arena.there); at[0]=9000; run_wall(pl,d); CHECK(at[0]==9000&&!want_city[0]); at[0]=at[2]=0; at[1]=300; memset(&score,0,sizeof score);
      GLOBAL(City*,CITIES)=oc; GLOBAL(unsigned,CITIES+4)=on; speed=sp; reload[0]=r0; reload[1]=r1; reload[2]=r2; shots=sh; cut_planets=cp; banner.until=0; }
    CHECK(AT(KILL_ENEMY)[0]==0x55); do_kill=game_kill; do_move=game_move; do_height=game_height; do_set_speed=ss; do_draw_beam=db; do_shine=game_glow_at; do_play=play_effect; lists_i[15]=oi; GLOBAL(int,TYPE_UFO)=oldt; GLOBAL(BYTE*,PLAYER)=oldp; GLOBAL(BYTE*,EARTH)=olde; GLOBAL(BYTE*,RAY_LISTS)=oldr; GLOBAL(BYTE,FREE_MODE)=mode; GLOBAL(BYTE*,GAME)[0x1880]=vr; was_playing=wp; want_spawn=0; message[0]=0; message_until=0; forget_enemies();
}

/* weapons in open space: all buttons stay, a megaton goes for the planet he looks at, and a blast bursts on what it hits */
static BYTE*space_broken; static int space_break(BYTE*p){ space_broken=p; return *(int*)(p+PLANET_KIND)<3; }
static BYTE*k_ufo; static int k_kills; static void __thiscall k_kill(BYTE*u,const float*at,const void*w,int h,const void*e){ (void)at; CHECK(w==(void*)1&&h==1&&e==(void*)2); k_ufo=u; k_kills++; }
static const WCHAR*m_text[4]; static void*m_pick[4]; static int m_items,m_on; static BYTE m_item[4][4]; static BYTE*m_add(void*m,const WCHAR*x,DWORD a,float*y,void*pk,void*o,DWORD b,DWORD c,DWORD d){ CHECK(m==(void*)1&&a==2&&o==(void*)3&&b==4&&c==5&&d==6); *y-=1; m_text[m_items]=x; m_pick[m_items]=pk; return m_item[m_items++]; } static void m_enable(BYTE*i){ CHECK(i==m_item[1]); m_on++; }
static int m_started; static void __cdecl m_start(void*w){ CHECK(w==(void*)77); m_started++; }
static void test_rogue(void)
{
    int i,k,q,sp=speed,r0=reload[0],sh=shots,cp=cut_planets; BYTE mode=GLOBAL(BYTE,FREE_MODE); float d=1/60.f; GLOBAL(BYTE,FREE_MODE)=1;
    /* the menu item */
    { AddItemFn a=add_item; void(*on)(BYTE*)=do_item_on; float y=9; void*pf; add_item=m_add; do_item_on=m_enable; CHECK(my_add_free((void*)1,L"Free",2,&y,(void*)9,(void*)3,4,5,6)==m_item[0]&&m_items==2&&m_on==1&&y==7&&!wcscmp(m_text[0],L"Free")&&!wcscmp(m_text[1],L"Roguelike"));
      pf=picks_free; CHECK(pf==AT(PICKS_FREE)); picks_free=(void*)m_start; rogue.picked=0; ((void(__cdecl*)(void*))m_pick[1])((void*)77); CHECK(rogue.picked==1&&m_started==1); ((void(__cdecl*)(void*))m_pick[0])((void*)77); CHECK(!rogue.picked&&m_started==2); picks_free=pf; add_item=a; do_item_on=on; }
    /* the sandbox gets its own back, everything is bought with points, and it's all gone when they beat you */
    quiet=0; memset(&score,0,sizeof score); speed=7; reload[0]=0; shots=6; cut_planets=1; health.beaten=0;
    start_run(); CHECK(rogue.on&&speed==2&&reload[0]==6&&reload[1]==6&&shots==0&&!cut_planets&&waves.number==1&&waves.to_come==3&&health.left==100&&!may_smash()&&!may_break()&&speeds[speed]==1&&reloads[reload[0]]==45);
    buy(BUY_SMASH); CHECK(!may_smash()&&strstr(message,"800 more")); for(i=0;i<50;i++) earn(HIT_BUILDING); earn(HIT_ENEMY); earn(HIT_WALKER); CHECK(score.points==900&&score.many==1&&score.count[HIT_BUILDING]==50); buy(BUY_SMASH); CHECK(may_smash()&&score.points==100&&score.all==900); buy(BUY_SMASH); CHECK(score.points==100&&strstr(message,"best"));
    score.points=1000000; for(i=0;i<SHOP;i++) for(k=0;k<9;k++) buy(i); CHECK(speeds[speed]==10&&reloads[reload[0]]==2&&reloads[reload[1]]==2&&reloads[reload[2]]==2&&shot_counts[shots]==7&&!cut_planets&&!may_break()&&health.left==300&&full_health()==300);
    for(i=0;i<SHOP;i++){ for(k=1;k<SHOP_STEPS&&shop[i].cost[k];k++) CHECK(shop[i].step[k]&&shop[i].cost[k]>shop[i].cost[k-1]); CHECK(k>1&&!price(i)&&shop[i].step[0]&&strlen(shop[i].about)>10&&strlen(shop[i].about)<70); }
    { static BYTE pl[4]; int a=score.count[HIT_PLANET]; earn_planet(pl,0); earn_planet(pl,0); earn_planet(pl+1,2); CHECK(score.count[HIT_PLANET]==a+1&&score.count[HIT_STAR]==1); }
    waves.shop=1; waves.bonus=200; menu_open=1; score.points=2500; score.many=0; memset(rogue.level,0,sizeof rogue.level); waves.offer[0]=BUY_JUMP; waves.offer[1]=BUY_KILL_HEAL; waves.offer[2]=-1; waves.offer[3]=BUY_CHANCE; rogue.row=1; message_until=0; k=pic_draws; show_middle(1); CHECK(pic_draws==k+1&&pic_w[MIDDLE]==SHOP_W&&pic_h[MIDDLE]==SHOP_H&&pic_size[MIDDLE]>.4f&&pic_size[MIDDLE]<1); save_pic(MIDDLE,"build/shop.raw"); show_middle(1); CHECK(pic_draws==k+1); { int n=0; for(i=0;i<SHOP_W*SHOP_H;i++) n+=pic[MIDDLE][i]==0xffffffff; CHECK(n>2500); for(n=i=0;i<SHOP_W*SHOP_H;i++) n+=!pic[MIDDLE][i]; CHECK(n>SHOP_W*SHOP_H/2); }
    { LARGE_INTEGER a,b,f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); for(i=0;i<5;i++) paint_shop(""); QueryPerformanceCounter(&b); printf("the shop takes %.1f ms to draw\n",(b.QuadPart-a.QuadPart)*200.0/f.QuadPart); }
    draw(1); CHECK(!strstr(shown,"SHOP")); menu_open=0; waves.shop=0; show_banner("WAVE 3","5 enemies",60000); show_middle(1); CHECK(pic_w[MIDDLE]==BANNER_W); save_pic(MIDDLE,"build/banner.raw"); banner.until=0; show_middle(1); CHECK(!pics[MIDDLE]);
    waves.shop=1; menu_open=1; rogue.row=0; score.points=30000; memset(rogue.level,0,sizeof rogue.level); use_run(); buy(BUY_CHARGE); CHECK(speeds[speed]==1&&strstr(message,"itself first")); { static BYTE pl[0x1100]; float*l=(float*)(pl+RELOAD_LEFT),*h=charge_of(pl); *l=0; *h=1; for(i=0;i<60;i++){ lock_megaton(pl,1,1/60.f); } CHECK(*l==45&&*h==0&&strstr(message,"locked")); buy(BUY_UNLOCK); CHECK(score.points==5000&&may_blast()); *h=1; lock_megaton(pl,1,.1f); CHECK(*l==0&&*h==1); *l=7; lock_megaton(pl,1,.1f); CHECK(*l==7); buy(BUY_CHARGE); CHECK(speeds[speed]==2); }
    { int n=waves.number,normal,size; float hard; rogue.on=1; rogue.level[BUY_POINTS]=0; arena.there=1; start_wave(7); size=waves.to_come; hard=waves.harder; normal=worth(HIT_ENEMY); CHECK(!waves.risk&&strstr(banner.big,"WAVE 7")&&!strstr(banner.small,"Double"));
      arena.there=1; start_wave(6); waves.shop=1; menu_open=1; rogue.row=RISK_ROW; keys_new[ENTER]=1; menu_arrows(); keys_new[ENTER]=0; CHECK(waves.number==7&&waves.risk&&!rogue.risk&&!waves.shop&&waves.to_come==size*3/2&&fabsf(waves.harder/hard-1.4f)<.001f&&worth(HIT_ENEMY)==normal*2&&worth(HIT_BUILDING)==2*destroyed[HIT_BUILDING].points*gives(BUY_POINTS)/100&&!strcmp(banner.big,"HARD WAVE 7")&&strstr(banner.small,". Double points"));
      end_wave(); CHECK(waves.bonus==2*wave_bonus(7)&&!waves.risk&&worth(HIT_ENEMY)==normal); waves.shop=1; rogue.row=NEXT_WAVE; keys_new[ENTER]=1; menu_arrows(); keys_new[ENTER]=0; CHECK(waves.number==8&&!waves.risk&&waves.to_come==wave_size(8));
      for(i=5;i<60;i+=5){ rogue.risk=1; start_wave(i); CHECK(waves.to_come>bosses_in(i)&&strstr(banner.small,". Double points")&&strlen(banner.small)<sizeof banner.small-1); } start_wave(n); waves.shop=1; menu_open=1; rogue.row=0; }
    { static const int keys[]={DOWN,DOWN,UP,UP,UP,UP,DOWN,DOWN,RIGHT}, rows[]={1,2,1,0,6,5,6,0,0}; for(i=0;i<COUNT(keys);i++){ memset(keys_new,0,sizeof keys_new); keys_new[keys[i]]=1; menu_arrows(); keys_new[keys[i]]=0; CHECK(rogue.row==rows[i]); } }
    memset(rogue.level,0,sizeof rogue.level); score.points=900; waves.offer[2]=BUY_SMASH; rogue.row=2; keys_new[ENTER]=1; menu_arrows(); CHECK(may_smash()&&score.points==100&&waves.offer[2]==-1); menu_arrows(); CHECK(score.points==100&&strstr(message,"already bought")); rogue.row=NEXT_WAVE; k=waves.number; menu_arrows(); keys_new[ENTER]=0; CHECK(waves.number==k+1&&!waves.shop&&!menu_open&&may_smash());
    score.points=1234; score.many=0; earn(HIT_ENEMY); show_hud(1); CHECK(pic_h[1]==PANEL_H); { int n=0,m=0; for(i=0;i<PANEL_W;i++) for(k=66;k<PANEL_H;k++){ unsigned c=pic[1][k*PANEL_W+i]; n+=c==0xffffffff; m+=c==0xff000000; } CHECK(n>150&&m>300); } save_pic(1,"build/stars.raw"); k=pic_draws; show_hud(1); CHECK(pic_draws==k);
    /* the random shop: four different ones, one he can pay for, nothing that's no use, and others after a swap that costs more each time */
    { int seen[SHOP]={0},was[4],n,j,c,o; for(n=0;n<3000;n++){ memset(rogue.level,0,sizeof rogue.level); memset(waves.offer,-1,sizeof waves.offer); waves.swaps=0; rogue.swaps=n%6; waves.number=1+n%25; score.points=n%7*400; fill_shop(); for(c=i=0;i<4;i++){ o=waves.offer[i]; CHECK(o>=0&&o<SHOP&&o!=BUY_CHARGE&&o!=BUY_MEGATON); seen[o]++; c+=price(o)<=score.points; for(j=0;j<i;j++) CHECK(waves.offer[j]!=o); } CHECK(c||score.points<300);
        memcpy(was,waves.offer,sizeof was); c=swap_price(); CHECK(c==100+100*(n%6)); score.points=c-1; swap_shop(); CHECK(!memcmp(was,waves.offer,sizeof was)&&!waves.swaps&&score.points==c-1); score.points=c+5; swap_shop(); CHECK(score.points==5&&waves.swaps==1&&swap_price()==c+100&&rogue.row==4); for(i=0;i<4;i++) for(j=0;j<4;j++) CHECK(waves.offer[i]!=was[j]); }
      c=swap_price(); start_wave(3); CHECK(swap_price()==c&&c>100&&!waves.swaps);      /* it stays that expensive in the next wave */
      for(i=0;i<SHOP;i++){ printf("%s %d, ",shop[i].name,seen[i]); CHECK((i==BUY_CHARGE||i==BUY_MEGATON)?!seen[i]:seen[i]>100); } printf("\n");
      rogue.level[BUY_UNLOCK]=1; for(n=0,c=0;n<300;n++){ fill_shop(); for(i=0;i<4;i++) c+=waves.offer[i]==BUY_CHARGE; } CHECK(c>10);
      for(i=0;i<SHOP;i++) for(k=0;k<SHOP_STEPS&&shop[i].step[k];k++) rogue.level[i]=k; fill_shop(); for(i=0;i<4;i++) CHECK(waves.offer[i]==-1); rogue.level[BUY_CHANCE]=0; waves.swaps=1; fill_shop(); CHECK(waves.offer[0]==BUY_CHANCE&&waves.offer[1]==-1);
      waves.shop=1; menu_open=1; waves.offer[0]=BUY_SMASH; rogue.level[BUY_SMASH]=0; score.points=5000; j=score.points-swap_price(); rogue.row=4; keys_new[ENTER]=1; menu_arrows(); keys_new[ENTER]=0; CHECK(score.points==j&&rogue.row==4); waves.shop=0; menu_open=0;
      /* the new ones */
      memset(rogue.level,0,sizeof rogue.level); health.beaten=health.safe=0; waves.harder=1; health.left=50; earn(HIT_ENEMY); CHECK(health.left==50); rogue.level[BUY_KILL_HEAL]=2; earn(HIT_ENEMY); earn(HIT_BUILDING); CHECK(health.left==60); health.left=95; earn(HIT_BOSS); CHECK(health.left==100);
      rogue.level[BUY_ARMOR]=2; hurt(10); CHECK(fabsf(health.left-93)<.01f); rogue.level[BUY_REST]=2; health.calm=0; run_health(1.4f); CHECK(health.left<94); run_health(.2f); CHECK(fabsf(health.left-100)<1.1f);
      rogue.level[BUY_POINTS]=3; score.points=0; earn(HIT_ENEMY); earn(HIT_BUILDING); CHECK(score.points==220); k=waves.number;
      rogue.level[BUY_CHANCE]=1; CHECK(hurt(9999)&&!(health.beaten>0)&&health.left==50&&!rogue.level[BUY_CHANCE]&&waves.number==k&&rogue.level[BUY_POINTS]==3&&!strcmp(banner.big,"SECOND CHANCE")); hurt(30); CHECK(health.left==50); rogue.level[BUY_REST]=0; run_health(2.1f); health.calm=0; hurt(10); CHECK(health.left==43);
      /* shield, slow motion, interest */
      memset(rogue.level,0,sizeof rogue.level); health.safe=health.shield=0; health.left=100; rogue.level[BUY_SHIELD]=3; hurt(40); CHECK(health.left==100&&health.shield==10&&strstr(message,"shield blocked")); hurt(40); CHECK(health.left==100); run_health(1); hurt(40); CHECK(health.left==60); run_health(9.1f); CHECK(health.shield<=0&&strstr(message,"is back")); hurt(40); CHECK(health.left>=60&&health.shield==10);
      waves.number=2; waves.shop=0; rogue.level[BUY_SHIELD]=0; health.left=30; CHECK(calm_time()==1); rogue.level[BUY_CALM]=2; CHECK(fabsf(calm_time()-.6f)<1e-4f); health.left=40; CHECK(calm_time()==1); health.left=30; waves.shop=1; CHECK(calm_time()==1); waves.shop=0; rogue.on=0; CHECK(calm_time()==1); rogue.on=1;
      waves.won=0; score.points=1000; end_wave(); CHECK(score.points==1000+wave_bonus(2)); rogue.level[BUY_INTEREST]=2; waves.shop=0; score.points=1000; end_wave(); CHECK(score.points==1100+wave_bonus(2)); waves.shop=0; score.points=900000; end_wave(); CHECK(score.points==902000+wave_bonus(2)); waves.shop=0;
      health.safe=health.shield=0; waves.number=1; waves.harder=1;
      banner.until=0; health.left=100; health.calm=0; memset(&score,0,sizeof score); memset(rogue.level,0,sizeof rogue.level); use_run(); }
    score.points=1234;
    CHECK(hurt(5000)&&strstr(banner.big,"BEAT")&&!score.points&&!score.all&&!rogue.swaps&&swap_price()==100&&rogue.on&&speed==2&&shots==0&&!may_smash()); health.beaten=0; health.left=full_health(); CHECK(health.left==100);
    stop_run(); CHECK(!rogue.on&&speed==7&&reload[0]==0&&shots==6&&cut_planets==1&&!waves.number&&may_smash()&&may_break()); menu_open=0; draw(1); show_hud(0); show_middle(0); memset(&score,0,sizeof score); 
    /* the turn: that direction ends up as the other one, and up stays up */
    srand(3); for(i=0;i<3000;i++){ float a[3],b[3],q4[4],m[16],o[3]; for(k=0;k<3;k++){ a[k]=rand()/16384.f-1; b[k]=rand()/16384.f-1; } if(!make_unit(a)||!make_unit(b)) continue; if(i==0){ a[0]=a[1]=0; a[2]=1; b[0]=b[1]=0; b[2]=-1; } turn_between(a,b,q4); { static void(WINAPI*mat)(float*,const float*); if(!mat) mat=(void*)GetProcAddress(LoadLibraryA("d3dx9_43.dll"),"D3DXMatrixRotationQuaternion"); if(!mat){ CHECK(!"d3dx"); break; } mat(m,q4); } for(k=0;k<3;k++) o[k]=a[0]*m[k]+a[1]*m[4+k]+a[2]*m[8+k]; q=fabsf(o[0]-b[0])+fabsf(o[1]-b[1])+fabsf(o[2]-b[2])<.01f; CHECK(q); if(!q) break; }
    /* a red dot on something that hangs on the enemy: it takes more hits, and turns to him */
    { static BYTE u[0x800],arm[0x800],part[0x40],obj[0x400]; static BYTE*parts[1]={part}; float at[3]={0,0,300},place[3]={0,0,0},*m=(float*)(u+0x70); void*g=(void*)kill_it; BYTE*dots[4];
      m[0]=m[5]=m[10]=m[15]=1; *(BYTE**)(u+FIRST_CHILD)=arm; *(BYTE***)(arm+0x20)=parts; *(int*)(arm+0x24)=1; *(BYTE**)part=AT(DOT_TABLE); *(BYTE**)(part+DOT_OBJECT)=obj; *(float*)(part+DOT_LEFT)=*(float*)(part+DOT_FULL)=1; for(k=0;k<3;k++){ ((float*)(obj+BOX))[k]=k==0?9:-1; ((float*)(obj+BOX))[k+3]=k==0?11:1; }
      CHECK(find_dots(u,dots,4,0,0)==1&&dots[0]==part); memset(hunters,0,sizeof hunters); hunters[0].ufo=u; hunters[0].chases=1; for(i=0;i<200;i++) face_him(0,place,at,d); CHECK(hunters[0].faces&&fabsf(hunters[0].turn[1]+.7071f)<.01f&&fabsf(hunters[0].turn[3]-.7071f)<.01f);
      memset(hunters,0,sizeof hunters); hunters[0].ufo=u; hunters[0].laser=1; hunters[0].age=1; run_tough(0); run_tough(0); CHECK(*(float*)(part+DOT_LEFT)==6&&*(float*)(part+DOT_FULL)==6&&hunters[0].lives==6); *(float*)(part+DOT_LEFT)=5; run_tough(0); CHECK(hunters[0].lives==5&&strstr(message,"5 more hits"));
      kill_it=k_kill; k_kills=0; megaton_until=0; my_kill(u,at,(void*)1,1,(void*)2); my_kill(u,at,(void*)1,1,(void*)2); CHECK(!k_kills&&hunters[0].lives==4&&*(float*)(part+DOT_LEFT)==4); hunters[0].age+=1; megaton_until=GetTickCount()+5000; my_kill(u,at,(void*)1,1,(void*)2); CHECK(hunters[0].lives==1&&!k_kills); hunters[0].age+=1; my_kill(u,at,(void*)1,1,(void*)2); CHECK(k_kills==1&&k_ufo==u); megaton_until=0;
      hunters[0].lives=4; *(float*)(part+DOT_LEFT)=0; my_kill(u,at,(void*)1,1,(void*)2); CHECK(k_kills==2); hunters[0].laser=0; my_kill(u,at,(void*)1,1,(void*)2); CHECK(k_kills==3); hunters[0].ufo=NULL; my_kill(u,at,(void*)1,1,(void*)2); CHECK(k_kills==4); kill_it=g; memset(hunters,0,sizeof hunters); }
    speed=sp; reload[0]=r0; shots=sh; cut_planets=cp; GLOBAL(BYTE,FREE_MODE)=mode; message[0]=0; message_until=0; forget_enemies();
}
static void test_space(void)
{
    static BYTE pl[0x1000],one[3][0x400],shot[0x400]; static BYTE*all[3]={one[0],one[1],one[2]}; static const float turn[12]={1,0,0,0,0,1,0,0,0,0,1,0},where[3][3]={{0,0,50},{0,0,200},{30,0,50}}; BYTE*oldp=GLOBAL(BYTE*,PLAYER),mode=GLOBAL(BYTE,FREE_MODE); int oldt=GLOBAL(int,TYPE_PLANET),i,n,olds=steps; List ol=lists_o[11],oi=lists_i[11]; int(*sb)(BYTE*)=start_break; UpdateFn ru=real_shot_update; float*eye,olde[3],*look=(float*)(pl+LOOKS_AT),*sv=(float*)(shot+SHOT_VELOCITY),*sa=(float*)(shot+SHOT_AT),*sw=(float*)(shot+SHOT_WAY); void*go=buttons_go,*off=buttons_off; BYTE**bg=buttons_game;
    GLOBAL(BYTE*,PLAYER)=pl; GLOBAL(BYTE,FREE_MODE)=1; GLOBAL(int,TYPE_PLANET)=11; lists_o[11].count=0; lists_i[11].items=all; lists_i[11].count=3; for(i=0;i<3;i++){ set_planet(one[i],turn,where[i],6); *(float*)(one[i]+SIZE)=6; } eye=(float*)(planet_scene()+0x2e0); memcpy(olde,eye,12); eye[0]=eye[1]=eye[2]=0; steps=0; step_in=fake_in; step_out=fake_out; do_play=fake_play; plays=0; start_break=space_break; real_shot_update=fake_shot; typing=0; trip_next=0; push.planet[0]=0; ruin.going=0; breaking_until=0; shot_ends=0;
    *(BYTE**)(pl+PLAYER_SCENE)=inner; pl[IN_SPACE]=1; pl[CAN_FIRE]=1; CHECK(planet_scene()==inner&&in_open_space(pl)&&!outside_galaxies(pl)); buttons_go=t_buttons_on; buttons_off=t_buttons_off; buttons_game=(BYTE**)AT(GAME);
    frame_buttons(pl,1,1); CHECK(buttons_end==1&&pl[HELD]&&pl[0x6b6]&&pl[0x6b8]&&buttons_frame[0xa3]&&buttons_frame[0x3b]&&buttons_ecx==GLOBAL(DWORD,GAME)); frame_buttons(pl,0,0); CHECK(pl[LET_GO]&&pl[0x6b7]);
    pl[GROUND_ONLY]=1; frame_buttons(pl,1,0); CHECK(buttons_end==2&&!pl[HELD]); pl[GROUND_ONLY]=0; pl[CAN_FIRE]=0; frame_buttons(pl,1,0); CHECK(buttons_end==2); pl[CAN_FIRE]=1; typing=1; frame_buttons(pl,1,0); CHECK(buttons_end==2); typing=0; GLOBAL(BYTE,FREE_MODE)=0; frame_buttons(pl,1,0); CHECK(buttons_end==2); GLOBAL(BYTE,FREE_MODE)=1; pl[IN_SPACE]=0; frame_buttons(pl,1,0); CHECK(buttons_end==2); pl[IN_SPACE]=1; frame_buttons(pl,0,0);
    { float w[3]={0,0,1}; CHECK(aimed_planet(eye,w)==one[0]); w[0]=.6f; make_unit(w); CHECK(aimed_planet(eye,w)==one[2]); w[0]=.17f; w[1]=0; w[2]=1; make_unit(w); CHECK(aimed_planet(eye,w)==one[0]); w[0]=0; w[2]=-1; CHECK(!aimed_planet(eye,w)); }
    *(BYTE**)(pl+PLAYER_SCENE)=planet_scene(); { look[2]=1; message[0]=0; throw_at_planet(pl,0); CHECK(!space_shot.going&&strstr(message,"Too weak")); throw_at_planet(pl,1); CHECK(space_shot.going&&space_shot.planet==one[0]&&shot_back.planet==one[0]&&shot_back.way[2]<-.99f); space_broken=NULL; for(n=0;n<50;n++) run_space_shot(1/60.f); CHECK(!space_broken&&!space_buttons(pl)); for(;n<62;n++) run_space_shot(1/60.f); CHECK(space_broken==one[0]&&!space_shot.going&&strstr(message,"breaking up")&&doomed()); breaking_until=0;
        *(int*)(one[0]+PLANET_KIND)=4; throw_at_planet(pl,1); run_space_shot(2); CHECK(strstr(message,"can't be broken")&&!doomed()); *(int*)(one[0]+PLANET_KIND)=0; look[2]=-1; throw_at_planet(pl,1); CHECK(!space_shot.going&&strstr(message,"no planet there")); look[2]=1; throw_at_planet(pl,1); one[0][0x1c]|=8; space_broken=NULL; run_space_shot(2); CHECK(!space_broken); one[0][0x1c]=0;
        for(i=0;i<2;i++){ memset(shot,0,sizeof shot); sw[2]=i?-1:1; sv[2]=25000*sw[2]; *(float*)(shot+SHOT_SPEED)=25000; *(float*)(shot+SHOT_RANGE)=50000; plays=0; for(n=0;n<200&&!shot[SHOT_LANDED];n++){ int hit=space_blast(pl,shot,1/60.f); CHECK(fabsf(*(float*)(shot+SHOT_SPEED)-125)<.01f&&fabsf(sv[2]-125*sw[2])<.01f&&fabsf(*(float*)(shot+SHOT_RANGE)-250)<.01f); if(!hit) sa[2]+=sv[2]/60; } CHECK(i?!plays&&n==200:plays==1&&fabsf(play_at[0][2]-44)<.1f&&(shot[0x1c]&8)&&n>15&&n<30); } } 
    CHECK(!steps); plays=0; steps=olds; memcpy(eye,olde,12); start_break=sb; real_shot_update=ru; buttons_go=go; buttons_off=off; buttons_game=bg; do_play=play_effect; GLOBAL(int,TYPE_PLANET)=oldt; lists_o[11]=ol; lists_i[11]=oi; GLOBAL(BYTE*,PLAYER)=oldp; GLOBAL(BYTE,FREE_MODE)=mode; breaking_until=0; message[0]=0; message_until=0; memset(&space_shot,0,sizeof space_shot); shot_back.planet=NULL;
}


/* travelling away from scenes that aren't on the map, and a trip that never ends */
static int lifts; static BYTE*lifted_piece; static float lifted_to[3]; static void fake_lift(BYTE*p,const float*to){ lifts++; lifted_piece=p; memcpy(lifted_to,to,12); }
static int crashes,launches; static float ball_was[4],launched[3]; static int bursts; static void fake_burst(BYTE*c,int ty){ CHECK(ty==177&&c); bursts++; } static int go_now; static int yes_go(void){ return go_now; } static float strong; static int cut_too; static void fake_crash(const float*b,const float*n,float g){ strong=g; cut_too=n!=NULL; if(n) CHECK(fabsf(sqrtf((n[0]-b[0])*(n[0]-b[0])+(n[1]-b[1])*(n[1]-b[1])+(n[2]-b[2])*(n[2]-b[2]))-5)<.1f); memcpy(ball_was,b,16); crashes++; }
static int hards; static BYTE*fake_launch(BYTE*o,const float*v,const float*s,float t,int h,float m){ (void)s;(void)m; CHECK(t==30); memcpy(launched,v,12); launches++; hards+=h; return part_of(o,PART_LOOSE); }
static int finds,glows; static float drawn[8]; static void __thiscall fake_arrow(BYTE*p,void*c,const float*a,const float*b,const float*w,float x,float y,const float*z){ (void)p;(void)c;(void)w;(void)z; memcpy(drawn,a,12); memcpy(drawn+3,b,12); drawn[6]=x; drawn[7]=y; }
static void fake_glow(BYTE*a,int z){ CHECK(a!=NULL); (void)z; glows++; }
static void __thiscall fake_find(BYTE*a,void*b,void*c,void*d,int e,unsigned f,int g){ (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g; finds++; }
static void test_lift(void)
{
  static BYTE scene[0x40],spot[0x200],pc[5][0x300],loose[0x200],held[0x10],still[0x10]; static List li[200],*tab[200]; static BYTE*sp[1]={spot},*ps[5],*with[2]={still,loose},*both[2]={loose,held},*none[1]={still}; int i; BYTE*was=GLOBAL(BYTE*,CURRENT_SCENE); int a=GLOBAL(int,TYPE_LIFT_SPOT),b=GLOBAL(int,TYPE_PIECE),c=GLOBAL(int,PART_LOOSE),d=GLOBAL(int,PART_LIFTED);
  for(i=0;i<200;i++) tab[i]=&li[i]; *(List***)(scene+0x1c)=tab; GLOBAL(BYTE*,CURRENT_SCENE)=scene; GLOBAL(int,TYPE_LIFT_SPOT)=21; GLOBAL(int,TYPE_PIECE)=14; GLOBAL(int,PART_LOOSE)=31; GLOBAL(int,PART_LIFTED)=32; *(int*)(loose+8)=31; *(int*)(held+8)=32; *(int*)(still+8)=33; do_lift=fake_lift;
  *(float*)(spot+0x60)=100; *(float*)(spot+0x64)=10; *(float*)(spot+0x68)=-50;
  for(i=0;i<5;i++){ float*x=(float*)(pc[i]+BOX); ps[i]=pc[i]; *(BYTE**)(pc[i]+0x110)=pc[i]; *(BYTE***)(pc[i]+0x20)=with; *(int*)(pc[i]+0x24)=2; *(float*)(pc[i]+0x60)=120; *(float*)(pc[i]+0x64)=3; *(float*)(pc[i]+0x68)=-60; x[0]=110; x[1]=5; x[2]=-70; x[3]=130; x[4]=45; x[5]=-50; }
  *(BYTE***)(pc[1]+0x20)=none; *(int*)(pc[1]+0x24)=1; *(BYTE***)(pc[2]+0x20)=both; pc[3][0x1c]=8; ((float*)(pc[4]+BOX))[0]=151; ((float*)(pc[4]+BOX))[3]=170;
  li[14].items=ps; li[14].count=5; *(DWORD*)(pc[0]+0x10c)=0xd0030; lift_pieces(); CHECK(!lifts&&*(DWORD*)(pc[0]+0x10c)==0xd0030&&*(DWORD*)(pc[1]+0x10c)==0); li[21].items=sp; li[21].count=1; lift_pieces(); CHECK(lifts==1&&lifted_piece==pc[0]&&lifted_to[0]==120&&lifted_to[1]==33&&lifted_to[2]==-60);   /* not a standing one, one that's lifted already, one that's going away or one too far off */
  ((float*)(pc[4]+BOX))[0]=149; ((float*)(pc[4]+BOX))[1]=60; ((float*)(pc[4]+BOX))[4]=80; ((float*)(pc[4]+BOX))[2]=-51; lift_pieces(); CHECK(lifts==1); *(BYTE***)(pc[0]+0x20)=both; lift_pieces(); CHECK(lifts==1); ((float*)(pc[4]+BOX))[1]=12; lift_pieces(); CHECK(lifts==2&&lifted_piece==pc[4]&&lifted_to[1]==26); lift_pieces(); CHECK(lifts==2); li[21].count=0; lift_pieces(); li[21].count=1; ((float*)(pc[4]+BOX))[0]=120; ((float*)(pc[4]+BOX))[1]=38; lift_pieces(); CHECK(lifts==3&&lifted_to[1]==3);   /* the next spot may lift it again */
  spot[0x1c]=8; i=lifts; lift_pieces(); CHECK(lifts==i); GLOBAL(BYTE*,CURRENT_SCENE)=NULL; lift_pieces(); CHECK(lifts==i);
  CHECK(AT(0x80d740)[0]==0x53&&AT(0x5e2440)[0]==0x8b&&AT(0x44b6c0)[0]!=0xcc);
  /* pulling: aim, hold, arrow, let go */
  { static BYTE pl[0x1000],eye[0x300]; BYTE*op=GLOBAL(BYTE*,PLAYER),*oc=GLOBAL(BYTE*,CAMERA),of=GLOBAL(BYTE,FREE_MODE); float*e=(float*)(pl+EYES),*l=(float*)(pl+LOOK),*q=(float*)(held+0x28); static BYTE part[0x80]; BYTE*lp[2]={loose,part}; int n=lifts;
    GLOBAL(BYTE*,PLAYER)=pl; GLOBAL(BYTE*,CAMERA)=eye; GLOBAL(BYTE,FREE_MODE)=1; GLOBAL(BYTE*,CURRENT_SCENE)=scene; *(int*)(part+8)=32; (void)q; do_glow=fake_glow; find_cars=fake_find; li[14].count=1; *(BYTE***)(pc[0]+0x20)=with; ((float*)(pc[0]+BOX))[0]=110; ((float*)(pc[0]+BOX))[1]=5; ((float*)(pc[0]+BOX))[2]=-70; ((float*)(pc[0]+BOX))[3]=130; ((float*)(pc[0]+BOX))[4]=45; ((float*)(pc[0]+BOX))[5]=-50;
     e[0]=0; e[1]=25; e[2]=-60; l[1]=1; memcpy(eye+0x200,e,12);
    CHECK(!aimed_piece(pl)); my_find_cars(scene,0,0,0,-1,0,1); CHECK(finds==1&&!pull.piece); pull_pieces(pl,1/60.f);          /* aimed up: a car search */
    l[1]=0; l[0]=1; *(BYTE**)(pl+0x854)=pl; my_find_cars(scene,0,0,0,-1,0,1); CHECK(finds==2&&!pull.piece); *(BYTE**)(pl+0x854)=NULL; my_find_cars(scene,0,0,0,-1,0,1); CHECK(finds==2&&pull.piece==pc[0]);
    pull_pieces(pl,1/60.f); CHECK(lifts==n+1&&glows==1&&pull.held&&fabsf(lifted_to[0]-(120-120+80+PULL_GAP))<.01f&&fabsf(lifted_to[1]-3)<.01f&&fabsf(lifted_to[2]+60)<.01f);   /* its longest side and 10 m away */
    *(BYTE***)(pc[0]+0x20)=lp; my_find_cars(scene,0,0,0,-1,0,1); pull_pieces(pl,1/60.f); CHECK(finds==2&&lifts==n+1&&*(float*)(part+0x58)==LIFT_TIME&&glows==1);
    { float*at=(float*)(part+0x10),*go=(float*)(part+0x28),was; int f; CHECK(fabsf(at[0]-9)<.01f&&go[0]==at[0]);      /* a tenth of the way, and no spring */
      for(f=0;f<20;f++){ was=at[0]; ((float*)(part+0x1c))[0]=9; my_find_cars(scene,0,0,0,-1,0,1); pull_pieces(pl,1/60.f); CHECK(at[0]>was&&at[0]<=90&&((float*)(part+0x1c))[0]==0); }
      was=at[0]; e[0]+=7; my_find_cars(scene,0,0,0,-1,0,1); pull_pieces(pl,1/60.f); CHECK(at[0]>was+7&&at[0]<97);                    /* along with him */
      pull_pieces(pl,1/60.f); CHECK(!pull.piece&&pull.held&&pull.coming);
      for(f=0;f<200&&pull.coming;f++){ was=at[0]; pull_pieces(pl,1/60.f); CHECK(at[0]>was&&at[0]<=97); } CHECK(!pull.coming&&fabsf(go[0]-97)<.01f); was=at[0]; pull_pieces(pl,1/60.f); CHECK(at[0]==was); e[0]-=7; }
    my_find_cars(scene,0,0,0,-1,0,1); CHECK(pull.piece==pc[0]); pc[0][0x1c]=8; pull_pieces(pl,1/60.f); CHECK(!pull.piece); pc[0][0x1c]=0;
    /* with VR controllers one yank is enough, it stays until it's thrown or he yanks again */
    { int f; float*at=(float*)(part+0x10),was; is_hand_play=yes_hands; pull.last=NULL; my_find_cars(scene,0,0,0,-1,0,1); pull_pieces(pl,1/60.f); CHECK(pull.piece==pc[0]); for(f=0;f<90;f++) pull_pieces(pl,1/60.f); CHECK(pull.piece==pc[0]&&pull.held&&*(float*)(part+0x58)==LIFT_TIME); was=at[0]; e[0]+=7; pull_pieces(pl,1/60.f); CHECK(at[0]>was+6.9f); e[0]-=7;
      { static const float v[3]={50,0,0},z[3]; void*keep=(void*)do_launch; int kl=launches; GLOBAL(int,TYPE_FAST_THROW)=178; do_launch=fake_launch; my_launch(pc[0],v,z,30,0,0); CHECK(!pull.piece); (void)keep; launches=kl; hards=0; memset(thrown,0,sizeof thrown); }
      pull_pieces(pl,1/60.f); my_find_cars(scene,0,0,0,-1,0,1); pull_pieces(pl,1/60.f); CHECK(pull.piece==pc[0]); my_find_cars(scene,0,0,0,-1,0,1); pull_pieces(pl,1/60.f); CHECK(pull.piece==pc[0]);   /* the same yank */
      pull_pieces(pl,1/60.f); pull.since-=1000; my_find_cars(scene,0,0,0,-1,0,1); pull_pieces(pl,1/60.f); CHECK(!pull.piece&&pull.wait); my_find_cars(scene,0,0,0,-1,0,1); pull_pieces(pl,1/60.f); CHECK(!pull.piece); pull_pieces(pl,1/60.f); CHECK(!pull.wait); is_hand_play=hand_play; launches=0; hards=0; memset(thrown,0,sizeof thrown); pull.yanking=0; }
    { static float a[3]={120,25,-60},b[3]={160,25,-60},w[3]={1,0,0}; draw_arrow=fake_arrow; *(BYTE**)(pl+CAN_THROW_THIS)=pc[0]; ((float*)(pc[0]+BOX))[4]=85; my_draw_arrow(pl,pl,a,b,w,3,4,w); CHECK(drawn[0]==120&&fabsf(drawn[1]-(85+19.2f))<.01f&&drawn[2]==-60&&drawn[3]==280&&drawn[4]==drawn[1]&&drawn[5]==-60&&drawn[6]==24&&drawn[7]==32);   /* twice as big, on the roof */
      *(BYTE**)(pl+CAN_THROW_THIS)=pl; my_draw_arrow(pl,pl,a,b,w,3,4,w); CHECK(drawn[1]==25&&drawn[3]==160&&drawn[6]==3); CHECK(AT(DRAWS_ARROW)[0]==0xe8&&AT(DRAW_ARROW)[0]==0x83); }
    { static const float v[3]={50,0,0},z[3]; BYTE*o=pc[0]; float*at=place_of(o),x=at[0],size=0; int f; const float*b=box_of(o); for(f=0;f<3;f++) size=fmaxf(size,b[f+3]-b[f]);
      GLOBAL(int,TYPE_FAST_THROW)=178; do_launch=fake_launch; do_crash=fake_crash; my_launch(pl,v,z,30,0,0); CHECK(launches==1&&launched[0]==50&&!hards);          /* a car stays as it is */
      my_launch(o,v,z,30,0,0); CHECK(launches==2&&launched[0]==300&&launched[1]==0&&hards==1); if(part_of(o,PART_LOOSE)) CHECK(part_of(o,PART_LOOSE)[LOOSE_BREAKS]==1);
      follow_thrown(1/60.f); CHECK(!crashes);
      for(f=0;f<60;f++){ at[0]+=f&1?2.4f:7.6f; follow_thrown(1/60.f); } CHECK(!crashes);                      /* uneven frames are no hit */
      for(f=0;f<9;f++) follow_thrown(1/60.f); CHECK(crashes==1&&fabsf(ball_was[0]-(at[0]+size/2))<.1f&&ball_was[3]>=25&&ball_was[3]<=60);
      for(f=0;f<60;f++) follow_thrown(1/60.f); CHECK(crashes==1);
      my_launch(o,v,z,30,0,0); for(f=0;f<20;f++){ at[0]+=5; follow_thrown(1/60.f); } o[0x1c]=8; follow_thrown(1/60.f); CHECK(crashes==2); o[0x1c]=0; follow_thrown(1/60.f); CHECK(crashes==2);    /* it broke */
      my_launch(o,v,z,30,0,0); for(f=0;f<20;f++){ at[0]+=5; follow_thrown(1/60.f); } at[0]+=9000; for(f=0;f<5;f++){ at[0]+=5; follow_thrown(1/60.f); } CHECK(crashes==2);    /* the world moved */
      my_launch(o,v,z,30,0,0); for(f=0;f<200;f++){ at[0]+=5*powf(-1,f/24); follow_thrown(1/60.f); } CHECK(crashes==2+CRASHES);    /* never more than that */
      { int c=crashes; float y=at[1],v=0; forget_throw(o); follow_dropped(o,0); for(f=0;f<120;f++){ v+=9.8f/60; at[1]-=v/60; follow_thrown(1/60.f); } CHECK(crashes==c);
        for(f=0;f<9;f++) follow_thrown(1/60.f); CHECK(crashes==c+1&&strong>.1f&&strong<.25f&&!cut_too&&ball_was[1]<at[1]&&ball_was[3]>=10);          /* fell for 2 s */
        my_launch(o,v?((const float[3]){50,0,0}):z,z,30,0,0); follow_dropped(o,0); for(f=0;f<20;f++){ at[0]+=5; follow_thrown(1/60.f); } for(f=0;f<9;f++) follow_thrown(1/60.f); CHECK(crashes==c+2&&strong==1&&cut_too);
        forget_throw(o); at[1]=y; }
      { static BYTE car[0x300]; static BYTE*cars[1]={car}; static const float fast[3]={50,0,0}; static List one; float*spot=place_of(car),*b2=(float*)(car+BOX); int c=crashes,l=launches,hh=hards;
        { List*old=tab[177]; do_burst=fake_burst; one.items=cars; one.count=1; tab[177]=&one; *(int*)(car+OBJECT_TYPE)=177; for(f=0;f<3;f++) b2[f+3]=4;
        CHECK(is_there(car,177,1)&&!is_there(car,-1,1)&&!is_there(pl,177,1));
        my_launch(car,fast,z,30,0,0); CHECK(launches==l+1&&launched[0]==300&&hards==hh);                       /* as fast as a piece */
        { int ty=GLOBAL(int,TYPE_BOMB); GLOBAL(int,TYPE_BOMB)=177; forget_throw(car); my_launch(car,fast,z,30,0,0); CHECK(launched[0]==50); for(f=0;f<8;f++) CHECK(thrown[f].piece!=car); GLOBAL(int,TYPE_BOMB)=ty; my_launch(car,fast,z,30,0,0); }
        for(f=0;f<20;f++){ spot[0]+=5; follow_thrown(1/60.f); } CHECK(crashes==c); one.count=0; follow_thrown(1/60.f); CHECK(crashes==c+1&&strong==.5f&&!cut_too&&ball_was[3]==10); one.count=1;     /* it blew up */
        my_launch(car,fast,z,30,0,0); for(f=0;f<90;f++){ static const float uneven[6]={3.8f,5,6.3f,3.8f,6.3f,4}; spot[0]+=f<4?1.5f:uneven[f/6%6]; follow_thrown(1/60.f); } CHECK(crashes==c+1);     /* starts late, then unsteady */
        for(f=0;f<14;f++) follow_thrown(1/60.f); CHECK(crashes==c+2); crashes--;
        my_launch(car,fast,z,30,0,0); for(f=0;f<14;f++){ spot[0]+=f<2?5:0; follow_thrown(1/60.f); } CHECK(crashes==c+2); crashes--;        /* a wall right there */
        memset(wear,0,sizeof wear); bursts=0;
        my_launch(car,fast,z,30,0,0); for(f=0;f<400;f++){ spot[0]+=5*powf(-1,f/24); follow_thrown(1/60.f); } CHECK(crashes==c+1+CAR_CRASHES&&bursts==1&&*wear_of(car)==0);     /* the last one is its end */
        crashes=c+1; my_launch(car,fast,z,30,0,0); for(f=0;f<100;f++){ spot[0]+=f<30?5:f<60?-1:0; follow_thrown(1/60.f); } CHECK(crashes==c+3&&strong>.2f&&strong<.4f&&*wear_of(car)==2);     /* counts on in the next throw */
        *(BYTE**)(pl+HELD_CAR)=car; watch_held_car(pl); my_launch(car,fast,z,30,0,0); CHECK(bursts==1); for(f=0;f<100;f++){ spot[0]+=f<30?5:f<60?-1:0; follow_thrown(1/60.f); } CHECK(bursts==2&&!held_car.car&&!*(BYTE**)(GLOBAL(BYTE*,PLAYER)+HELD_CAR)); *(BYTE**)(pl+HELD_CAR)=NULL; crashes=c+2; memset(wear,0,sizeof wear);           /* it bounces off one wall into the next */
        *(BYTE**)(pl+HELD_CAR)=car; watch_held_car(pl); for(f=0;f<30;f++) follow_thrown(1/60.f); *(BYTE**)(pl+HELD_CAR)=NULL; watch_held_car(pl);
        for(f=0;f<60;f++){ spot[1]-=.8f; follow_thrown(1/60.f); } CHECK(crashes==c+2); for(f=0;f<9;f++) follow_thrown(1/60.f); CHECK(crashes==c+3&&strong>.2f&&strong<.28f&&!cut_too);      /* let go of */
        *(BYTE**)(pl+HELD_CAR)=car; watch_held_car(pl); one.count=0; *(BYTE**)(pl+HELD_CAR)=NULL; watch_held_car(pl); for(f=0;f<30;f++) follow_thrown(1/60.f); CHECK(crashes==c+3); one.count=1;
        forget_throw(car); my_launch(car,fast,z,30,0,0); for(f=0;f<1790;f++){ spot[0]+=1.5f; if(f<60) spot[0]+=3; follow_thrown(1/60.f); } one.count=0; c=crashes; for(f=0;f<9;f++) follow_thrown(1/60.f); CHECK(crashes==c); one.count=1;     /* its time was up */
        forget_throw(car); follow_dropped(car,1); for(f=0;f<8;f++){ spot[0]+=.7f; follow_thrown(1/60.f); } for(f=0;f<60;f++) follow_thrown(1/60.f); CHECK(crashes==c);          /* only stopped floating */
        { static BYTE up[0x100]; static BYTE*ups[1]={up}; int l2; *(int*)(up+8)=GLOBAL(int,PART_LIFTED); is_letting_go=yes_go; go_now=0; *(BYTE***)(car+0x20)=ups; *(int*)(car+0x24)=1;
          forget_throw(car); l2=launches; *(BYTE**)(pl+HELD_CAR)=car; watch_held_car(pl); let_go(pl); CHECK(launches==l2); go_now=1; *(DWORD*)(car+0x10c)=CAN_THROW|5; let_go(pl);
          CHECK(launches==l2+1&&launched[1]==-1&&!*(BYTE**)(pl+HELD_CAR)&&*(DWORD*)(car+0x10c)==5&&pull.wait); let_go(pl); CHECK(launches==l2+1);
          l2=finds; my_find_cars(scene,0,0,0,-1,0,1); CHECK(finds==l2&&!pull.piece); pull_pieces(pl,1/60.f); CHECK(pull.wait); pull_pieces(pl,1/60.f); CHECK(!pull.wait);     /* only after the right button is up */
          c=crashes; watch_held_car(pl); for(f=0;f<60;f++){ spot[1]-=.8f; follow_thrown(1/60.f); } for(f=0;f<9;f++) follow_thrown(1/60.f); CHECK(crashes==c+1);
          go_now=0; let_go(pl); go_now=1; l2=launches; let_go(pl); CHECK(launches==l2); go_now=0; let_go(pl); }
        tab[177]=old; } }
      at[0]=x; CHECK(AT(THROWS)[0]==0xe8&&AT(LAUNCH)[0]==0xa1&&AT(DAMAGE)[0]==0x83&&AT(SHATTER)[0]==0x55); do_launch=game_launch; do_crash=game_crash; }
    CHECK(AT(FINDS_CARS)[0]==0xe8); stop_pulling(); CHECK(!pull.last); do_glow=game_glow; GLOBAL(BYTE*,PLAYER)=op; GLOBAL(BYTE*,CAMERA)=oc; GLOBAL(BYTE,FREE_MODE)=of; *(BYTE***)(pc[0]+0x20)=with; }
  do_lift=game_lift; GLOBAL(BYTE*,CURRENT_SCENE)=was; GLOBAL(int,TYPE_LIFT_SPOT)=a; GLOBAL(int,TYPE_PIECE)=b; GLOBAL(int,PART_LOOSE)=c; GLOBAL(int,PART_LIFTED)=d;
}
static int went; static void __thiscall fake_step(BYTE*a,float t){ (void)a; CHECK(t==.5f); went++; }
static char ran[256]; static void note_run(const char*t){ strcpy(ran,t); went++; } static BYTE*seen_place[2]; static void look_run(const char*t){ (void)t; seen_place[0]=*(BYTE**)(((BYTE*)lists_o[GLOBAL(int,TYPE_SUBSCENE)].items[0])+SCENE_PLACE); went++; }
static float set_to[3]; static int sets; static void keep_speed(BYTE*p,const float*v){ (void)p; memcpy(set_to,v,12); sets++; }
static void test_found(void)     /* what testing in the real game brought up */
{
    static BYTE pl[0x1000],town[0x400],earth[0x400],look[2][0x40]; static City list[2]; float*at=(float*)(pl+0x194),was[3]={1,2,3}; int i,on=GLOBAL(int,CITIES+4),oldp=GLOBAL(int,TYPE_PLANET);
    BYTE*olds=GLOBAL(BYTE*,PLAYER),*oldt=GLOBAL(BYTE*,TOWN); City*oc=GLOBAL(City*,CITIES);
    /* a map that stayed behind, and a trip to where he already is */
    GLOBAL(BYTE*,PLAYER)=pl; GLOBAL(BYTE*,TOWN)=town; GLOBAL(City*,CITIES)=list; GLOBAL(int,CITIES+4)=2; list[0].name="london"; list[1].name="paris"; *(int*)(town+TOWN_NUMBER)=1;
    CHECK(!lost_the_map()); at[2]=-200000; CHECK(lost_the_map()&&!here_already("paris")); *(BYTE**)(pl+GOING_TO)=earth; CHECK(!lost_the_map()); *(BYTE**)(pl+GOING_TO)=NULL; at[2]=0;
    CHECK(here_already("paris")&&!here_already("london")); at[0]=30000; CHECK(!here_already("paris")); at[0]=0; pl[IN_SPACE]=1; CHECK(!here_already("paris")); pl[IN_SPACE]=0;
    *(int*)(town+TOWN_NUMBER)=-1; strcpy(last_trip,"london"); CHECK(here_already("london")&&!here_already("paris")); last_trip[0]=0;
    /* pieces wear their own planet's look, not that of the moon drawn last */
    *(BYTE**)(earth+PLANET_LOOK)=look[0]; *(const char**)(look[1]+8)="Planet_0x12_moon"; CHECK(look_of_planet(earth,look[1])==look[0]&&look_of_planet(NULL,look[1])==look[1]); *(const char**)(look[1]+8)="Sun"; CHECK(look_of_planet(earth,look[1])==look[1]); *(BYTE**)(earth+PLANET_LOOK)=NULL; *(const char**)(look[1]+8)="Planet_0x12_moon"; CHECK(look_of_planet(earth,look[1])==look[1]);
    /* the ray's trail: as it was in a city, thin on a planet in space, nothing on anything else there */
    GLOBAL(int,TYPE_PLANET)=11; *(int*)(earth+0x14)=11; *(float*)(earth+SIZE)=6; CHECK(trail_width(earth,10)==10); pl[IN_SPACE]=1; { BYTE fm=GLOBAL(BYTE,FREE_MODE); GLOBAL(BYTE,FREE_MODE)=1; CHECK(in_free_mode()); CHECK(fabsf(trail_width(earth,10)-6*TRAIL_WIDE)<1e-5f); *(int*)(earth+0x14)=12; CHECK(trail_width(earth,10)==0); GLOBAL(BYTE,FREE_MODE)=fm; }
    /* cutting a planet: he stays at first, and after that only what throws him back is taken out */
    { void(*o)(BYTE*,const float*)=(void*)do_set_speed; float t=props.time; int sp=props.split; float*v=(float*)(pl+PLAYER_SPEED); do_set_speed=(void*)keep_speed; props.split=1; props.time=1; *(float*)(pl+BEAM_ON)=1; ((float*)(pl+BEAM_WAY))[0]=2; at[0]=-50; v[0]=-9; v[1]=4;
      no_recoil(pl,was); CHECK(sets==1&&at[0]==1&&at[1]==2&&at[2]==3&&!set_to[0]&&!set_to[1]); props.time=HOLD_AFTER_CUT+1; at[0]=-50; at[1]=7; no_recoil(pl,was); CHECK(sets==2&&fabsf(at[0]-1)<1e-4f&&at[1]==7&&!set_to[0]&&set_to[1]==4);
      at[0]=5; no_recoil(pl,was); CHECK(sets==2&&at[0]==5); *(float*)(pl+BEAM_ON)=0; at[0]=-50; no_recoil(pl,was); CHECK(sets==2&&at[0]==-50); do_set_speed=(void*)o; props.split=sp; props.time=t; }
    /* the game's own choice, with numbers that aren't numbers: it says -1 and the mod makes that 0 */
    { static float spots[0x100],one[0x40]; int c; *(void**)&real_choose=AT(CHOOSES_SPOT); for(i=0;i<0x100;i++) spots[i]=NAN; for(i=0;i<0x40;i++) one[i]=NAN; c=real_choose(spots,one); printf("the game chooses %d\n",c); CHECK(c<0&&!choose_spot(spots,NULL,one)); }
    GLOBAL(BYTE*,PLAYER)=olds; GLOBAL(BYTE*,TOWN)=oldt; GLOBAL(City*,CITIES)=oc; GLOBAL(int,CITIES+4)=on; GLOBAL(int,TYPE_PLANET)=oldp;
}
static void test_travel(void)
{
    static BYTE pl[0x1000]; BYTE*old=GLOBAL(BYTE*,PLAYER),**to=(BYTE**)(pl+GOING_TO);
    real_travel_step=fake_step; GLOBAL(BYTE*,PLAYER)=pl; memset(&travel,0,sizeof travel);
    /* smoke: from the edge of a hole, once per building, gone when nothing of the building is left there, or when it's the oldest */
    { List**tabs_was; static BYTE obs[40][0x200]; static List fx; static BYTE*fxs[40]; List oldl=lists_o[14],oldi=lists_i[14]; int k,olde=GLOBAL(int,TYPE_EFFECT),oldp=was_playing; BYTE*olds=GLOBAL(BYTE*,CURRENT_SCENE); float ball[4]={100,50,100,20},me[3]={0,0,0}; char*note="";
      (void)note; GLOBAL(int,TYPE_EFFECT)=14; GLOBAL(BYTE*,CURRENT_SCENE)=outer; for(k=0;k<40;k++) fxs[k]=obs[k]; fx.items=fxs; fx.count=40; lists_o[14]=fx; { static List*tab[200]; tab[14]=&lists_o[14]; tabs_was=*(List***)(outer+0x1c); *(List***)(outer+0x1c)=tab; } sm_obs=&obs[0][0];
      do_buildings=fake_buildings; do_smoke=fake_smoke; do_clear_smoke=fake_clear; real_cut=fake_cut; forget_smoke(); was_playing=1; sm_made=sm_cleared=0;
      { int yes; unsigned oldp=GLOBAL(unsigned,CUT_PLANE); GLOBAL(unsigned,CUT_PLANE)=0xffffffff; CHECK(oldp==0xffffffff||oldp==0); smoke_delay=0; smoke_chance=.5f; sm_cuts=1; sm_number=7; for(k=yes=0;k<400;k++){ int m=sm_made; forget_smoke(); my_cut(ball,NULL,0); run_smoke(me,0); yes+=sm_made>m; } CHECK(yes>140&&yes<260); smoke_chance=0; forget_smoke(); sm_made=0; my_cut(ball,NULL,0); run_smoke(me,0); CHECK(!sm_made&&!hit_count); smoke_chance=1; forget_smoke(); sm_made=0; smoke_delay=.3f; my_cut(ball,NULL,0); run_smoke(me,.1f); CHECK(hit_count==1&&!sm_made); run_smoke(me,.25f); CHECK(!hit_count&&sm_made==1); smoke_delay=0; GLOBAL(unsigned,CUT_PLANE)=0x3f800000; forget_smoke(); my_cut(ball,NULL,0); CHECK(hit_count==1&&hits[0].ball[3]==SLICE_EDGE&&hits[0].hole==SLICE_SMOKE); GLOBAL(unsigned,CUT_PLANE)=0xffffffff; forget_smoke(); sm_made=sm_cleared=0; }
      sm_cuts=0; my_cut(ball,NULL,0); CHECK(!hit_count); sm_cuts=1; was_playing=0; my_cut(ball,NULL,0); CHECK(!hit_count); was_playing=1; sm_number=0; my_cut(ball,NULL,0); CHECK(hit_count==1); run_smoke(me,0); CHECK(!hit_count&&!sm_made);
      sm_number=7; for(k=0;k<33;k++){ ball[0]=100+k*30; my_cut(ball,NULL,0); my_cut(ball,NULL,0); } ball[0]=100; CHECK(hit_count==32); for(k=0;k<32;k++) run_smoke(me,0); CHECK(!hit_count); forget_smoke(); sm_made=sm_cleared=0; my_cut(ball,NULL,0); run_smoke(me,0); CHECK(sm_made==1&&sm_at[1]<31&&fabs(sm_size-20/15.f)<.01&&smokes[0].building==7&&smokes[0].moves);
      for(k=0;k<60;k++) run_smoke(me,.1f); CHECK(!sm_cleared&&smokes[0].object); *(float*)(obs[0]+0x60)+=5; for(k=0;k<30;k++) run_smoke(me,.1f); CHECK(fabs(smokes[0].at[0]-105)<.01);
      me[0]=9000; sm_number=8; for(k=0;k<30;k++) run_smoke(me,.1f); CHECK(!sm_cleared); me[0]=0; for(k=0;k<30;k++) run_smoke(me,.1f); CHECK(sm_cleared==1&&!smokes[0].object);
      for(k=0;k<SMOKES+2;k++){ ball[0]=1000+k*100; my_cut(ball,NULL,0); run_smoke(me,0); } CHECK(sm_made==SMOKES+3&&sm_cleared==3); obs[5][0x1c]|=8; me[0]=1500; for(k=0;k<30;k++) run_smoke(me,.1f); CHECK(sm_cleared==3); for(k=0;k<SMOKES;k++) CHECK(smokes[k].object!=obs[5]);
      stop_pulling(); sm_made=0; me[0]=0; ball[0]=50; real_slice=fake_slice; { BYTE*p1=NULL,*p2=NULL; sm_cuts=0; CHECK(my_slice(ball,&p1,(void*)5,&p2,1)==77&&!hit_count); sm_cuts=1; my_slice(ball,&p1,(void*)5,&p2,1); my_slice(ball,&p1,(void*)5,&p2,1); CHECK(hit_count==1); }
      run_smoke(me,0); CHECK(sm_made==1&&sm_size==1);
      /* a thin building beside a wide hole is found too, and the smoke starts at it */
      stop_pulling(); sm_made=0; do_buildings=thin_building; { float wide[4]={100,50,100,25}; note_hit(wide,25,25); note_hit(wide,25,25); CHECK(hit_count==1); run_smoke(me,0); CHECK(sm_made==1&&smokes[0].building==12&&fabs(sm_at[0]-88)<4&&fabs(sm_at[2]-91)<4&&sm_at[1]<46); for(k=0;k<30;k++) run_smoke(me,.1f); CHECK(smokes[0].object!=NULL); }
      /* flying through: only when fast, once per wall, before he's there */
      stop_pulling(); do_buildings=fl_buildings; do_break_line=fake_line; do_play=fl_play; fl_blasts=0; memset(&flight,0,sizeof flight); { float x; me[1]=50; for(x=0;x<990;x+=2){ me[0]=x; fly_through(me,.02f); } CHECK(!fl_breaks&&!fl_looks); for(x=700;x<990;x+=5){ me[0]=x; fly_through(me,.02f); if(fl_breaks) break; }
        CHECK(fl_breaks==1&&x<985&&x>930&&fl_line[0]>985&&fl_line[0]<=1005&&fl_line[3]>fl_line[0]&&fl_line[1]==50&&fl_line[4]==50&&fl_line[6]==TUNNEL&&hit_count==1&&hits[0].building==3&&fl_blasts==1&&fabsf(fl_at[0]-fl_line[0])<.01f); hit_count=0; k=fl_breaks; me[0]=5000000; fly_through(me,.02f); me[0]=990; fly_through(me,.02f); CHECK(fl_breaks==k); was_playing=0; fly_through(me,.02f); CHECK(!flight.known); was_playing=1; me[0]=1000; fly_through(me,0); CHECK(!flight.known); me[1]=0; me[0]=0; }
      { static BYTE thing[0x200]; float p[3]={1,2,3},w[3]={10,0,0}; Touch x; memset(&x,0,sizeof x); x.v[0]=(DWORD)p; x.v[1]=(DWORD)w; x.v[10]=(DWORD)(thing+0x144); x.v[11]=77; sm_number=0; do_buildings=fake_buildings; real_touch[0]=real_touch[1]=real_touch[2]=fake_touch; *(int*)(thing+0x14)=GLOBAL(int,TYPE_UFO)+1;
        flight.known=2; flight.since=.1f; flight.speed[0]=300; flight.speed[1]=flight.speed[2]=0; was_playing=1; tunnels=5;
        tc_hit=0; CHECK(!touch_scene(x)&&p[0]==1); tc_hit=1; tc_up=0; CHECK(!touch_scene(x)&&p[0]==1&&w[0]==10&&w[2]==0); CHECK(!touch_mesh(x)&&!touch_object(x)&&w[0]==10);
        *(int*)(thing+0x14)=GLOBAL(int,TYPE_UFO); CHECK(touch_object(x)==1&&w[0]==-5); w[0]=10; w[2]=0; tc_up=9; CHECK(touch_scene(x)==1&&w[1]==9); w[0]=10; w[1]=w[2]=0; tc_up=0;
        { static int kinds[3]; static BYTE place[16]; List all; BYTE *was=GLOBAL(BYTE*,0xa97f04); kinds[0]=901; kinds[1]=GLOBAL(int,TYPE_PIECE); kinds[2]=902; all.items=(BYTE**)kinds; all.count=3;      /* pieces of a broken planet don't stop him */
          chunks.count=0; CHECK(without_pieces(&all)==&all); chunks.count=1; chunks.scene=place; CHECK(without_pieces(&all)!=&all); GLOBAL(BYTE*,0xa97f04)=place;
          { char got[2]={0}; real_look=fake_look; CHECK(look_around(place,NULL,(float*)got,&all,got+1,2,7)==5&&lk_types!=&all&&lk_types->count==2&&lk_rest==(DWORD)place+(DWORD)got*2+1+9); chunks.count=0; CHECK(look_around(place,NULL,(float*)got,&all,got+1,2,7)==5&&lk_types==&all); chunks.count=1; }
          CHECK(without_pieces(NULL)==NULL); { List *f=without_pieces(&all); CHECK(f!=&all&&f->count==2&&(int)f->items[0]==901&&(int)f->items[1]==902&&all.count==3); }
          all.count=65; CHECK(without_pieces(&all)==&all); chunks.count=0; chunks.scene=NULL; GLOBAL(BYTE*,0xa97f04)=was; }
        flight.since=2; CHECK(touch_scene(x)==1); w[0]=10; w[2]=0; sm_number=5; CHECK(!touch_scene(x)&&w[0]==10); sm_number=0; flight.since=.1f; flight.speed[0]=50; CHECK(touch_scene(x)==1); flight.known=0; }
      /* the part of the building that's left smokes, and nothing when it's gone */
      forget_smoke(); sm_made=0; do_buildings=thin_building; { float in[3]={100,40,91}; note_hit_on(in,TUNNEL,TUNNEL,12); note_hit_on(in,TUNNEL,TUNNEL,12); CHECK(hit_count==1); run_smoke(me,0); CHECK(sm_made==1&&smokes[0].building==12&&fabs(sm_at[0]-88)<4); forget_smoke(); sm_made=0; note_hit_on(in,TUNNEL,TUNNEL,13); run_smoke(me,0); CHECK(!sm_made&&!hit_count); }
      connect_touch(); CHECK(AT(0x5be119)+5+*(int*)(AT(0x5be119)+1)==(BYTE*)look_around&&(BYTE*)real_look==AT(0x455a50)); CHECK(AT(0x5ba854)+5+*(int*)(AT(0x5ba854)+1)==(BYTE*)touch_scene); CHECK(AT(0x5baa86)+5+*(int*)(AT(0x5baa86)+1)==(BYTE*)touch_scene&&AT(0x5bab7a)+5+*(int*)(AT(0x5bab7a)+1)==(BYTE*)touch_mesh&&AT(0x5bb4da)+5+*(int*)(AT(0x5bb4da)+1)==(BYTE*)touch_mesh&&AT(0x5bb466)+5+*(int*)(AT(0x5bb466)+1)==(BYTE*)touch_object);
      CHECK(fl_blasts==1); do_play=play_effect; do_break_line=game_break_line; do_buildings=fake_buildings; CHECK(AT(BREAK_LINE)[0]==0x83);
      { float b[4]={0}; CHECK(connect_enemy_hits()); CHECK(!connect_enemy_hits()); real_damage=fake_damage; real_touch_damage=fake_touch_damage; damage_quiet=0; my_enemy_damage("",b,2,3,4,b); my_enemy_touch(1,2,3); CHECK(damage_quiet==2&&quiet==0); }
      for(k=0;k<COUNT(slices);k++) CHECK(change_call(slices[k],SLICE,my_slice)); CHECK(change_call(0x743b5d,CUT,my_cut)&&change_call(0x743919,CUT,my_cut)&&change_call(0x7bec46,CUT,my_cut));
      stop_pulling(); for(k=0;k<SMOKES;k++) CHECK(!smokes[k].object);
      CHECK(AT(FINDS_BUILDINGS)[0]==0x83&&AT(CUT)[0]==0x55); do_buildings=game_buildings; do_smoke=game_smoke; do_clear_smoke=game_clear_smoke; GLOBAL(int,TYPE_EFFECT)=olde; GLOBAL(BYTE*,CURRENT_SCENE)=olds; *(List***)(outer+0x1c)=tabs_was; lists_o[14]=oldl; lists_i[14]=oldi; was_playing=oldp; }
    { static BYTE*hold; static BYTE fakep[0x100]; static const char*other[2]; int num=5; const char*same="go_nowhere"; const char*away="zanjan"; BYTE*kept=trip_fake;
      CHECK(change_call(COMPARES_NAME,COMPARE_NAME,my_compare_name)&&change_call(FINDS_INSIDE,FIND_INSIDE,my_find_inside));
      compare_name=(void*)AT(COMPARE_NAME); find_inside=(void*)AT(FIND_INSIDE); trip_fake=NULL; hold=fakep; other[0]=away; ((int*)other)[1]=6;
      CHECK(my_compare_name((BYTE*)8,other)==1); CHECK(!my_find_inside((BYTE*)0x74,&hold,&num)&&num==-1);
      trip_fake=fakep; *(const char**)(fakep+8)=same; *(int*)(fakep+12)=10; CHECK(my_compare_name((BYTE*)8,other)==1); num=5; CHECK(!my_find_inside((BYTE*)0x74,&hold,&num)&&num==-1);
      other[0]=same; ((int*)other)[1]=10; CHECK(my_compare_name((BYTE*)8,other)==0); trip_fake=kept; }
    CHECK(change_call(TRAVEL_STEP,UPDATE_SCENE,my_travel_step)); CHECK(!change_call(TRAVEL_STEP,UPDATE_SCENE,my_travel_step));
    *to=pl; my_travel_step(pl,.5f); my_travel_step(pl,.5f); CHECK(went==2&&*to==pl&&travel.steps==2); travel.start-=TRAVEL_TIME+100; my_travel_step(pl,.5f); CHECK(!*to&&travel.gave_up&&!travel.steps);
    travel.gave_up=0; *to=pl; my_travel_step(pl,.5f); travel.start-=TRAVEL_TIME+100; travel.last-=4000; my_travel_step(pl,.5f); CHECK(*to==pl&&!travel.gave_up); *to=NULL; my_travel_step(pl,.5f); CHECK(!travel.steps&&!travel.gave_up); GLOBAL(BYTE*,PLAYER)=old; went=0;
}

static int nearest_calls; static void __cdecl fake_nearest(void){ nearest_calls++; }
static void test_light(void)
{
    static BYTE star[0x500],eye[0x300]; BYTE*oldeye=GLOBAL(BYTE*,CAMERA); float at[3]={5,6,7},red[3]={1,.35f,.3f}; static const DWORD reads[]={0x6c957e,0x6c9651,0x6c968b,0x6c96dd}; int i;
    GLOBAL(BYTE*,CAMERA)=eye; ((float*)(star+0x60))[0]=100; memset(&dusk,0,sizeof dusk); GLOBAL(BYTE*,NEAREST_STAR)=star; CHECK(connect_light()); CHECK(light_star==star); CHECK(!connect_light());
    for(i=0;i<4;i++){ BYTE*code=AT(reads[i]); CHECK(*(BYTE***)(code+(*code==0xa1?1:2))==&light_star); }
    { BYTE*call=AT(0x6c92ba); CHECK(call+5+*(int*)(call+1)==(BYTE*)my_nearest); }
    real_nearest=fake_nearest; keep_light(at,red); my_nearest(); CHECK(nearest_calls==1&&light_star==gone_star); ((float*)(eye+0x200))[0]=90; my_nearest(); CHECK(light_star==star); ((float*)(eye+0x200))[0]=0;
    GLOBAL(BYTE*,NEAREST_STAR)=NULL; my_nearest(); CHECK(light_star==gone_star&&!*(int*)(gone_star+0xe0)&&((float*)(gone_star+0x60))[1]==6&&((float*)(gone_star+0x210))[1]==.35f);
    GLOBAL(BYTE*,NEAREST_STAR)=star; dusk.going=0; my_nearest(); CHECK(light_star==star);
    GLOBAL(BYTE*,NEAREST_STAR)=NULL; my_nearest(); CHECK(!light_star); GLOBAL(BYTE*,CAMERA)=oldeye;
}

int main(int c,char**v){ do_new_pit=no_pit; int i; setvbuf(stdout,NULL,_IONBF,0); (void)c; if(!map_game(v[1])){puts("could not map the game");return 1;} printf("game code mapped at %p\n",base); mega=&t_api;
  CHECK(right_game()); test_light(); test_trip(); test_travel(); test_found(); test_cutter(); test_blast(); test_beams(); test_balls();
  /* the reader, with the game's code */
  { Reader r={{(char*)AT(EMPTY_TEXT),1,1},NULL,0,-1}; const char*s="  // note\n  CScriptX { }"; 
    ((void(__thiscall*)(Reader*,const char*,unsigned,const char*))AT(0x82f9b0))(&r,s,strlen(s),NULL); CHECK(r.length==strlen(s)); CHECK(r.position==0); CHECK(r.data&&!strcmp(r.data,s));
    ((void(__thiscall*)(Reader*,int))AT(0x82f530))(&r,0); printf("reader stops at: %s\n",r.data+r.position); CHECK(!strncmp(r.data+r.position,"CScriptX",8)); ((void(__cdecl*)(void*))GLOBAL(void*,0x9ea2cc))(r.data); }
  /* enemies in two scenes, removed with the game's own function */
  GLOBAL(int,TYPE_UFO)=5; GLOBAL(int,TYPE_SUBSCENE)=6; GLOBAL(int,TYPE_BOMB)=7; GLOBAL(int,TYPE_GRAVITY_BOMB)=8; GLOBAL(int,TYPE_DRILL_BOMB)=9; GLOBAL(int,TYPE_TITLE)=10;
  for(i=0;i<200;i++){tab_o[i]=&lists_o[i];tab_i[i]=&lists_i[i];} *(List***)(outer+0x1c)=tab_o; *(List***)(inner+0x1c)=tab_i;
  ufos_o[0]=ufo_mem[0]; ufos_i[0]=ufo_mem[1]; ufos_i[1]=ufo_mem[2]; lists_o[5].items=ufos_o; lists_o[5].count=1; lists_i[5].items=ufos_i; lists_i[5].count=2; sub_items[0]=subs; lists_o[6].items=sub_items; lists_o[6].count=1; *(BYTE**)(subs+0x190)=inner;
  *(BYTE**)(game_app+0x7c)=outer; GLOBAL(BYTE*,GAME)=game_app;
  CHECK(count_everywhere(TYPE_UFO)==3); CHECK(remove_everywhere(TYPE_UFO)==3); CHECK(*(int*)(outer+0x110)==1); CHECK(*(int*)(inner+0x110)==2); CHECK(remove_everywhere(TYPE_UFO)==0); CHECK(remove_everywhere(TYPE_BOMB)==0);
  /* enemy chains: the crash was a -> b with nothing back from b */
  { BYTE*a=ufo_mem[1],*b=ufo_mem[2]; 
#define LINK(u,o) (*(BYTE**)((u)+(o)))
    a[UFO_OPEN]=b[UFO_OPEN]=1; LINK(a,UFO_AFTER)=b; LINK(b,UFO_BEFORE)=a; CHECK(tidy_groups()==0&&LINK(a,UFO_AFTER)==b&&LINK(b,UFO_BEFORE)==a&&!a[UFO_OPEN]&&!b[UFO_OPEN]);
    LINK(b,UFO_BEFORE)=NULL; CHECK(tidy_groups()==1&&!LINK(a,UFO_AFTER)); LINK(b,UFO_BEFORE)=(BYTE*)0x10; LINK(a,UFO_AFTER)=(BYTE*)0x20; CHECK(tidy_groups()==2&&!LINK(a,UFO_AFTER)&&!LINK(b,UFO_BEFORE)); }
  /* the planet breaker: aimed too flat, fizzling out, left to the game, missing, aimed up, not held long enough, planet already going */
  { static BYTE pl[0x1000],s[0x280]; BYTE*old=GLOBAL(BYTE*,PLAYER); BYTE of=GLOBAL(BYTE,FREE_MODE); GLOBAL(BYTE*,PLAYER)=pl; GLOBAL(BYTE,FREE_MODE)=1; GLOBAL(void*,DEFORMER)=pl; *(void**)(pl+NEAR_PLANET)=pl; BYTE*oe=GLOBAL(BYTE*,EARTH); GLOBAL(BYTE*,EARTH)=pl; start_break=fake_break; real_shot_update=fake_shot; start_blast=fake_blast; *(int*)(subs+RESTART_IN)=-1; *(float*)(subs+BLAST_ENDS)=-1e30f;
    shot_ends=1; breaking_until=0; fire(s,1,31,-.05f); CHECK(blasts==1&&blast_at[0]==0&&blast_at[1]>0&&blast_at[1]<500&&s[SHOT_BREAKER]&&(s[0x1c]&8));
    shot_ends=2; breaking_until=0; fire(s,2,31,-.05f); CHECK(blasts==1&&s[SHOT_BREAKER]); *(float*)(subs+BLAST_ENDS)=-1e30f;
    shot_ends=0; breaking_until=0; fire(s,3,31,-.9f); CHECK(blasts==2);
    breaking_until=0; fire(s,4,31,.8f); CHECK(blasts==2&&!s[SHOT_BREAKER]&&strstr(message,"Aim at the ground")); message[0]=0; message_until=0;
    shot_ends=1; fire(s,5,8,-.9f); CHECK(blasts==2&&!s[SHOT_BREAKER]);
    breaking_until=GetTickCount()+5000; fire(s,6,31,-.9f); CHECK(blasts==2&&!s[SHOT_BREAKER]); breaking_until=0;
    GLOBAL(void*,DEFORMER)=NULL; fire(s,7,31,-.9f); CHECK(blasts==2&&far_breaks==1); breaking_until=0;
    /* another planet: any aim inside its own area, towards it in open space, none near, not charged */
    { static BYTE mars[0x400]; *(void**)(pl+NEAR_PLANET)=mars; GLOBAL(void*,DEFORMER)=pl; shot_ends=0; fire(s,8,31,.8f); CHECK(blasts==2&&far_breaks==2&&(s[0x1c]&8)); breaking_until=0;
      pl[IN_SPACE]=1; *(float*)(mars+0x64)=90000; fire(s,9,31,-.9f); CHECK(far_breaks==2); fire(s,10,31,.9f); CHECK(far_breaks==3); breaking_until=0; fire(s,11,8,.9f); CHECK(far_breaks==3); pl[IN_SPACE]=0;
      *(void**)(pl+NEAR_PLANET)=NULL; fire(s,12,31,-.9f); CHECK(blasts==2&&far_breaks==3); CHECK(!strcmp(planet_name(NULL),"none")&&!strcmp(class_name(NULL),"nothing")); }
    /* several in the air at once: each is looked at once, and keeps its own part */
    { static BYTE a[0x280],b[0x280],c[0x280]; int n,was=next_flight,fb=far_breaks,boom=blasts; *(void**)(pl+NEAR_PLANET)=pl; GLOBAL(void*,DEFORMER)=pl; shot_ends=0; breaking_until=0;
      ready_shot(a,20,-.9f); charge=8; my_shot_update(a,NULL,1/600.f); ready_shot(b,21,-.9f); charge=31; my_shot_update(b,NULL,1/600.f); CHECK(!a[SHOT_BREAKER]&&b[SHOT_BREAKER]);
      charge=31; for(n=0;n<30;n++){ my_shot_update(a,NULL,1/600.f); my_shot_update(b,NULL,1/600.f); } CHECK(next_flight==was+2&&charge==31&&!a[SHOT_BREAKER]&&b[SHOT_BREAKER]);      /* charging the next one changes neither */
      ready_shot(c,22,-.9f); my_shot_update(c,NULL,1/600.f); CHECK(c[SHOT_BREAKER]&&next_flight==was+3);
      for(n=0;n<600;n++){ BYTE*all[3]={a,b,c}; int q; for(q=0;q<3;q++) if(!all[q][SHOT_LANDED]&&!(all[q][0x1c]&8)) my_shot_update(all[q],NULL,1/600.f); }
      CHECK(blasts==boom+1&&far_breaks==fb&&(b[0x1c]&8)&&!(a[0x1c]&8)&&!(c[0x1c]&8)&&!c[SHOT_BREAKER]&&next_flight==was+3); }
    GLOBAL(BYTE*,EARTH)=oe; breaking_until=0; message[0]=0; message_until=0; GLOBAL(BYTE*,PLAYER)=old; GLOBAL(BYTE,FREE_MODE)=of; charge=0; }
  /* the supernova: smooth, grows, white before the star goes, clear at the end */
  { float s,l,w,ps=1,pw=0,t; for(t=0;t<9.1f;t+=1/60.f){ nova_look(t,&s,&l,&w); CHECK(s>.15f&&s<1.75f&&l>.4f&&l<5&&w>=0&&w<=1); CHECK(t>NOVA_BLAST-NOVA_FALL||(fabs(s-ps)<.045f&&w==0)); CHECK(fabs(s-ps)<.1f&&fabs(w-pw)<.16f); ps=s; pw=w; if(t>=NOVA_BLAST&&t<NOVA_BLAST+.3f)CHECK(w==1); } CHECK(w==0); }
  /* run it on a stand-in star with the game's own scene code */
  { static BYTE star[0x400]; static BYTE*stars[1]; static BYTE pl[0x1000]; int k; BYTE*oldp=GLOBAL(BYTE*,PLAYER); GLOBAL(BYTE*,PLAYER)=pl; GLOBAL(int,TYPE_PLANET)=11; stars[0]=star; lists_o[11].items=stars; lists_o[11].count=1; static BYTE ring[2][0x400]; static BYTE*rings[2]={ring[0],ring[1]}; int oldt=GLOBAL(int,TYPE_RING); List oldl=lists_o[12]; GLOBAL(int,TYPE_RING)=12; lists_o[12].items=rings; lists_o[12].count=2; *(const char**)(star+8)="saturn"; *(const char**)(ring[0]+8)="other_ring"; *(const char**)(ring[1]+8)="saturn_ring"; *(float*)(ring[0]+0x60)=50; *(float*)(star+SIZE)=2; *(int*)(star+PLANET_KIND)=2; nova.star=star; nova.size=2; nova.color[0]=1; nova.time=0; nova.going=1; nova.kind=2; nova.next=0; nova.look=&star_looks[YELLOW]; nova.radius=2; nova.seen_from[0]=9; nova.belts=0; plays=0; do_play=fake_play; step_in=fake_in; step_out=fake_out;
    for(k=0;k<60*5;k++)run_nova(1/60.f); CHECK(*(float*)(star+SIZE)>2.4f&&*(float*)(star+AIR_COLOR)>1.5f&&nova.going&&flashed==0); printf("star is %.2f times bigger, %.2f times brighter\n",*(float*)(star+SIZE)/2,*(float*)(star+AIR_COLOR));
    for(;k<60*6+20;k++)run_nova(1/60.f); CHECK(!nova.star&&(star[0x1c]&8)&&flashed==1&&!steps); printf("%d flares\n",plays); CHECK(plays>12&&plays<60); for(i=0;i<plays;i++) CHECK(play_at[i][0]>=0&&play_size[i]>0); plays=0; do_play=play_effect; CHECK((ring[1][0x1c]&8)&&!(ring[0][0x1c]&8)); lists_o[12]=oldl; GLOBAL(int,TYPE_RING)=oldt; for(;k<60*10;k++)run_nova(1/60.f); CHECK(!nova.going&&flashed==0);
    lists_o[11].count=0; nova.star=star; nova.time=0; nova.going=1; flashed=1; run_nova(1/60.f); CHECK(!nova.going&&flashed==0); nova.star=NULL; GLOBAL(BYTE*,PLAYER)=oldp; }
  /* a gas planet: smooth, shrinks to a small core, bursts, clears */
  { float s,l,w,ps=1,pw=0,t; for(t=0;t<9.1f;t+=1/60.f){ gas_look(t,&s,&l,&w); CHECK(s>.1f&&s<1.03f&&l>=1&&l<=3&&w>=0&&w<=.81f); CHECK(fabs(s-ps)<.03f&&fabs(w-pw)<.08f); ps=s; pw=w; } CHECK(w==0&&s<.13f); }
  /* a rocky planet: eruptions on the side facing the player, faster and faster, one disk and flash at the burst, then nothing */
  { static BYTE pl[0x400]; static BYTE*pls[1]; int k,early=0,late=0,i; float d,side,t; static BYTE player[0x1000]; BYTE*oldp=GLOBAL(BYTE*,PLAYER); int oldt=GLOBAL(int,TYPE_PLANET); List oldl=lists_o[11]; GLOBAL(BYTE*,PLAYER)=player; GLOBAL(int,TYPE_PLANET)=11; pls[0]=pl; lists_o[11].items=pls; lists_o[11].count=1; step_in=fake_in; step_out=fake_out; do_play=fake_play;
    memset(&rock,0,sizeof rock); strcpy(rock.planet,"mars"); *(const char**)(pl+8)="mars"; pl[0x1c]=8; rock.going=1; rock.radius=2; rock.middle[0]=5; rock.seen_from[0]=20; flashed=0; plays=0;
    for(k=0;k<60*14;k++){ int was=plays; t=rock.time; run_rock(1/60.f); CHECK(plays-was<=2&&!steps); if(t<2)early=plays; if(t<NOVA_BLAST-.02f){ late=plays; CHECK(flashed==0); for(;was<plays;was++){ for(d=side=0,i=0;i<3;i++){ float v=play_at[was][i]-(i?0:5); d+=v*v; if(!i)side=v; } CHECK(fabs(sqrt(d)-2.12)<.01&&side>=0); } } }
    printf("%d eruptions in 2 s, %d in 6, %d in all\n",early,late,plays); CHECK(early>=4&&late>early*4&&plays>late+5&&plays<120&&play_size[plays-1]<play_size[late]*1.1f&&!rock.going&&flashed==0);
    rock.going=1; rock.time=0; rock.next=0; plays=0; run_rock(3); CHECK(plays==3); run_rock(1/60.f); CHECK(plays==3);     /* one slow frame */
    pl[0x1c]=0; rock.next=0; k=plays; run_rock(1/60.f); CHECK(!rock.going&&plays==k); rock.going=1;     /* a new one after a restart */
    /* its ring goes at the burst: found by where it is, whatever it's called, and no other one */
    { static BYTE ring[3][0x400]; static BYTE*rings[3]={ring[0],ring[1],ring[2]}; int oldr=GLOBAL(int,TYPE_RING); List oldrl=lists_o[12]; float out[13]; GLOBAL(int,TYPE_RING)=12; lists_o[12].items=rings; lists_o[12].count=3; pl[0x1c]=8;
      for(i=0;i<3;i++){ *(const char**)(ring[i]+8)=i==2?"":"ring"; for(k=0;k<4;k++) ((float*)(ring[i]+0x70))[k*5]=k<3?3:1; } *(float*)(ring[0]+0x60)=30; *(float*)(ring[1]+0x60)=5; ring[2][0x1c]=8; *(float*)(ring[2]+0x60)=5; *(float*)(ring[1]+0x1e0)=2*2*RING_EDGE;
      CHECK(ring_place(planet_scene(),"mars",rock.middle,2)==1&&find_ring(planet_scene(),"mars",rock.middle,2,out)&&CLOSE_TO(out[5],1)&&CLOSE_TO(out[12],2));
      *(void**)(ring[1]+0xe0)=ring; CHECK(ring_place(planet_scene(),"mars",rock.middle,2)==-1); *(float*)(ring[1]+0xa0)=5.5f; CHECK(ring_place(planet_scene(),"mars",rock.middle,2)==1);
      rock.going=1; rock.ringed=1; rock.time=0; rock.next=99; for(k=0;k<60*6-2;k++) run_rock(1/60.f); CHECK(!(ring[1][0x1c]&8)&&rock.ringed); for(k=0;k<12;k++) run_rock(1/60.f); CHECK((ring[1][0x1c]&8)&&!(ring[0][0x1c]&8)&&!rock.ringed&&!steps);
      CHECK(ring_place(planet_scene(),"mars",rock.middle,2)==-1&&!find_ring(planet_scene(),"mars",rock.middle,2,out)); GLOBAL(int,TYPE_RING)=oldr; lists_o[12]=oldrl; rock.time=0; rock.next=0; rock.going=1; }
    lists_o[11].count=0; rock.next=0; run_rock(1/60.f); CHECK(!rock.going&&!steps); lists_o[11]=oldl; GLOBAL(int,TYPE_PLANET)=oldt; GLOBAL(BYTE*,PLAYER)=oldp; do_play=play_effect; }
  /* the chunks: whole at first, a crack that opens, then apart; the rest of the planet's place and size stays */
  { float planet[16]={2,0,0,0, 0,2,0,0, 0,0,2,0, 10,20,30,1},m[16],was=0,t; Chunk k={0}; int i,j,n; k.middle[0]=1; k.way[0]=1; k.axis[1]=1; k.speed=.5f; k.spin=.3f;
    for(t=0;t<CHUNKS_END-3;t+=1/60.f){ float at[3],away=0; chunk_matrix(&k,t,3,planet,m); for(j=0;j<3;j++) at[j]=k.middle[0]*m[j]+m[12+j]; away=at[0]-12; CHECK(away>=was&&away-was<.12f&&fabs(at[1]-20)<.001&&fabs(at[2]-30)<.001); was=away; for(i=0;i<3;i++) CHECK(fabs(m[i*4]*m[i*4]+m[i*4+1]*m[i*4+1]+m[i*4+2]*m[i*4+2]-4)<.001); if(t<.02f) CHECK(away<.03f); if(t<NOVA_BLAST) CHECK(away<.9f); } CHECK(was>8);
    chunk_matrix(&k,CHUNKS_END,3,planet,m); CHECK(fabs(m[0])<.01);
    static BYTE obj[3][0x400]; static BYTE*objs[3]; int oldt=GLOBAL(int,TYPE_PIECE); List oldl=lists_o[14]; GLOBAL(int,TYPE_PIECE)=14; for(i=0;i<3;i++) objs[i]=obj[i]; lists_o[14].items=objs; lists_o[14].count=3; step_in=fake_in; step_out=fake_out; do_place=fake_place_chunk; do_cool=fake_cool;
    static BYTE player2[0x1000],pl2[0x400]; static BYTE*pls2[1]={pl2}; BYTE*oldp=GLOBAL(BYTE*,PLAYER); int oldk=GLOBAL(int,TYPE_PLANET); List oldpl=lists_o[11]; GLOBAL(BYTE*,PLAYER)=player2; GLOBAL(int,TYPE_PLANET)=11; lists_o[11].items=pls2; lists_o[11].count=1;
    memset(&chunks,0,sizeof chunks); chunks.count=2; chunks.scene=outer; chunks.size=1; memcpy(chunks.matrix,planet,sizeof planet); for(i=0;i<2;i++){ chunks.chunk[i]=k; chunks.chunk[i].object=obj[i+1]; }
    run_chunks(1/60.f); CHECK(placed==2&&chunks.count==2); for(n=0;n<60*46;n++) run_chunks(1/60.f); CHECK(!chunks.count&&(obj[1][0x1c]&8)&&(obj[2][0x1c]&8)&&!(obj[0][0x1c]&8)&&!steps); n=placed; run_chunks(1/60.f); CHECK(placed==n);
    chunks.count=2; chunks.time=1; for(i=0;i<2;i++) chunks.chunk[i].object=obj[i+1]; lists_o[14].count=2; run_chunks(1/60.f); CHECK(!chunks.count);      /* the game dropped one */
    lists_o[14]=oldl; GLOBAL(int,TYPE_PIECE)=oldt; do_place=place_chunk; do_cool=cool_glow; lists_o[11]=oldpl; GLOBAL(int,TYPE_PLANET)=oldk; GLOBAL(BYTE*,PLAYER)=oldp; }
  test_props(); test_map(); test_cut(); test_galaxy(); test_space(); test_fall(); test_slice(); test_enemies(); test_rogue(); test_lift();
  /* changing the game's effects: every setting goes back exactly, curves and colours included */
  { static BYTE copy[3][0x200],copy2[10][64]; int k,p; get_part=fake_part; for(k=0;k<3;k++)for(p=0;p<0x200;p++)parts_mem[k][p]=(BYTE)(k*7+p*3); for(k=0;k<10;k++)for(p=0;p<64;p++)points_mem[k][p]=(BYTE)(k+p*5);
    p=0; for(k=1;k<3;k++){ static const int at[]={0x28,0x3c,0xd4,0x14c}; int q; for(q=0;q<4;q++){ *(BYTE**)(parts_mem[k]+at[q]+8)=points_mem[p++]; *(int*)(parts_mem[k]+at[q]+12)=1; } *(BYTE**)(parts_mem[k]+0x11c+16)=points_mem[p++]; *(int*)(parts_mem[k]+0x11c+20)=2; }
    memcpy(copy,parts_mem,sizeof copy); memcpy(copy2,points_mem,sizeof copy2);
    { float c[3]={.1f,.2f,.3f}; fit_ring(10); gas_disk(c); printf("%d settings changed\n",changes); CHECK(changes>20&&changes<COUNT(changed)); CHECK(*(float*)(parts_mem[0]+0x10)==60&&*(float*)(parts_mem[0]+0x20)==.2f&&*(float*)(parts_mem[1]+0x3c)==6.5f&&*(int*)(parts_mem[1]+0x78)==50); CHECK(*(float*)(parts_mem[2]+0x120)==.2f&&*(float*)(points_mem[9]+20+8)==.2f&&*(float*)(points_mem[1]+4)==6.5f); }
    effect_left=EFFECT_TIME; for(k=0;k<60*23;k++)run_nova(1/60.f); CHECK(changes>0); for(;k<60*25;k++)run_nova(1/60.f); CHECK(!changes&&!memcmp(copy,parts_mem,sizeof copy)&&!memcmp(copy2,points_mem,sizeof copy2));
    /* leaving Free Mode halfway through puts them back too */
    rock_settings(3.4f); printf("%d settings changed for a rock\n",changes); CHECK(changes>15&&changes<COUNT(changed)&&*(int*)(parts_mem[1]+0x78)==48&&*(float*)(points_mem[9]+8)==.6f&&*(float*)(points_mem[9]+20+8)==.13f); put_effects_back(); CHECK(!memcmp(copy,parts_mem,sizeof copy)&&!memcmp(copy2,points_mem,sizeof copy2)); effect_left=0;
    { float c[3]={.1f,.2f,.3f}; BYTE of=GLOBAL(BYTE,FREE_MODE); fit_ring(10); gas_disk(c); effect_left=9; nova.going=1; GLOBAL(BYTE,FREE_MODE)=0; frame(); CHECK(!changes&&!effect_left&&!nova.going&&!memcmp(copy,parts_mem,sizeof copy)&&!memcmp(copy2,points_mem,sizeof copy2)); GLOBAL(BYTE,FREE_MODE)=of; } }
  { static BYTE pl[0x400]; static const char*nm="neptune"; float c[3]; *(const char**)(pl+8)=nm; gas_colour(pl,c); CHECK(c[2]==1&&c[0]<.4f); *(const char**)(pl+8)="x"; gas_colour(pl,c); CHECK(c[0]==1); *(float*)(pl+AIR_COLOR+4)=.5f; gas_colour(pl,c); CHECK(c[1]==1&&c[0]==0); }
  /* each power gets its own cooldown, and a wait that's already longer is cut */
  { static BYTE pl[0x1000]; BYTE*old=GLOBAL(BYTE*,PLAYER); BYTE of=GLOBAL(BYTE,FREE_MODE); UpdateFn ou=real_update; float*l=(float*)(pl+RELOAD_LEFT),*g=&GLOBAL(float,POWER_RELOADS); CHECK(g[0]==45&&g[1]==45&&g[2]==45);
    GLOBAL(BYTE*,PLAYER)=pl; GLOBAL(BYTE,FREE_MODE)=1; real_update=fake_player; *(int*)(subs+RESTART_IN)=-1; reload[0]=6; reload[1]=0; reload[2]=2; l[0]=l[1]=l[2]=45; my_update(pl,NULL,1/60.f);
    CHECK(g[0]==45&&g[1]==.1f&&g[2]==2); CHECK(l[0]==45&&l[1]==.1f&&l[2]==2); reload[1]=reload[2]=6; l[0]=0; my_update(pl,NULL,1/60.f); CHECK(g[1]==45&&g[2]==45);
    /* a mission gets the game's own cooldowns, whether the menu or the mission comes first; Free Mode gets the chosen ones again */
    { int way; for(way=0;way<2;way++){ reload[0]=0; reload[1]=1; reload[2]=7; GLOBAL(BYTE,FREE_MODE)=1; my_update(pl,NULL,1/60.f); my_update(pl,NULL,1/60.f); CHECK(g[0]==.1f&&g[1]==1&&g[2]==90); GLOBAL(BYTE,FREE_MODE)=0; if(way) frame(); else my_update(pl,NULL,1/60.f); CHECK(g[0]==45&&g[1]==45&&g[2]==45&&!reloads_changed); } reload[0]=reload[1]=reload[2]=6; }
    enemy_count=0; message[0]=0; message_until=0; GLOBAL(BYTE*,PLAYER)=old; GLOBAL(BYTE,FREE_MODE)=of; real_update=ou; }
  /* the restart notice */
  { static BYTE pl[0x1000]; int*ti=(int*)(subs+RESTART_IN); float*tf=(float*)ti; pl[CASUALTIES_COUNT]=1; *ti=-1; watch_restart(pl); CHECK(!pl[CASUALTIES_COUNT]&&!message[0]&&*ti==-1);
    *tf=15; watch_restart(pl); CHECK(*ti==-1&&!message[0]); *tf=20; watch_restart(pl); CHECK(*ti==-1); *tf=6; watch_restart(pl); CHECK(*ti==-1);
    *tf=21.48f; watch_restart(pl); CHECK(*tf==21.48f&&strstr(message,"breaking up")); *tf=14; watch_restart(pl); CHECK(*tf==14); *tf=.5f; watch_restart(pl); CHECK(*tf==.5f);
    *ti=-1; watch_restart(pl); *tf=15; watch_restart(pl); CHECK(*ti==-1); message[0]=0; message_until=0; }
  /* the game log */
  /* the stick looks up and down in VR: same sums as the game's, steps, smooth, limits, level, and nothing outside VR */
  { static BYTE pl[0x1000]; BYTE*g=game_app,*gs=GLOBAL(BYTE*,PLAYER),*gg=GLOBAL(BYTE*,GAME),keep[0x1a00]; GLOBAL(BYTE*,GAME)=g; float*y=(float*)(pl+STICK_RIGHT_Y),*tilt=(float*)(pl+TILT),*head=(float*)(pl+HEAD),turn[4]={0,.6f,0,.8f},o[4],e[4],q[4]={.1f,.7f,.1f,.7f}; int k; BYTE fm=GLOBAL(BYTE,FREE_MODE);
    float*(WINAPI*real)(float*,const float*,const float*)=(void*)GetProcAddress(LoadLibraryA("d3dx9_43.dll"),"D3DXQuaternionMultiply"); CHECK(real!=NULL); if(!real) real=(void*)multiply; memcpy(keep,g,sizeof keep);
#define SAME(a,b) (fabsf(a[0]-b[0])+fabsf(a[1]-b[1])+fabsf(a[2]-b[2])+fabsf(a[3]-b[3])<1e-4f)
#define FORWARD_Y(q) (2*(q[1]*q[2]-q[3]*q[0]))
    tilt[3]=head[3]=1; real(e,turn,q); multiply(o,turn,q); CHECK(SAME(o,e)); g[VR_ON]=1; g[TURN_STEPS]=0; g[INVERTED]=0; g[TURN_FAST]=0; *(int*)(g+TURN_MODE)=0; GLOBAL(BYTE*,PLAYER)=pl; GLOBAL(BYTE,FREE_MODE)=1; CHECK(in_free_mode());
    CHECK(may_pitch(pl)); my_body(o,turn,tilt); CHECK(SAME(o,turn)); *y=1; move_pitch(pl,.01f); CHECK(pitch.now>.1f&&pitch.now<.2f); for(k=0;k<50;k++) move_pitch(pl,.01f); CHECK(fabsf(pitch.now-QUARTER/2)<1e-4f);
    my_body(o,turn,tilt); CHECK(fabsf(FORWARD_Y(o)-.7071f)<.001f&&fabsf(2*(o[0]*o[1]+o[2]*o[3]))<.001f); my_head(e,head,turn); CHECK(SAME(o,e));
    for(k=0;k<4;k++){ *y=0; move_pitch(pl,.05f); *y=1; move_pitch(pl,.05f); move_pitch(pl,.05f); move_pitch(pl,.05f); } CHECK(fabsf(pitch.now-QUARTER)<1e-4f); *y=0; move_pitch(pl,.01f); g[INVERTED]=1; *y=1; move_pitch(pl,.05f); move_pitch(pl,.05f); CHECK(fabsf(pitch.now-QUARTER/2)<1e-4f); g[INVERTED]=0;
    *(int*)(g+TURN_MODE)=1; *y=-1; for(k=0;k<200;k++) move_pitch(pl,.01f); CHECK(pitch.now==0); *y=0; move_pitch(pl,.01f); *y=-1; for(k=0;k<100;k++) move_pitch(pl,.01f); CHECK(fabsf(pitch.now+1.366f)<.01f); my_body(o,turn,tilt); CHECK(FORWARD_Y(o)<-.9f);
    *(float*)(pl+STICK_RIGHT_X)=1.1f; move_pitch(pl,.05f); CHECK(fabsf(pitch.now+1.366f)<.01f); g[VR_ON]=0; my_body(o,turn,tilt); CHECK(SAME(o,turn)&&!pitch.now); CHECK(connect_pitch());
    memcpy(g,keep,sizeof keep); GLOBAL(BYTE*,GAME)=gg; GLOBAL(BYTE*,PLAYER)=gs; GLOBAL(BYTE,FREE_MODE)=fm; }
  /* VR controllers: the time with both hands together is the charge, also for the planet breaker */
  { static BYTE pl[0x1000]; float*h=(float*)(pl+HANDS_TIME); CHECK((BYTE*)charge_of(pl)==pl+HOLD); is_hand_play=yes_hands; CHECK(charge_of(pl)==h); *(float*)(pl+HOLD)=1.4f; *h=1.6f; charge=0; watch_game(pl,1.4f); CHECK(charge==1.6f); *h=PLANET_HOLD+.1f; message[0]=0; watch_game(pl,PLANET_HOLD-.1f); CHECK(charge>PLANET_HOLD&&strstr(message,"ready")); *h=0; watch_game(pl,PLANET_HOLD+.1f); CHECK(charge>PLANET_HOLD); is_hand_play=hand_play; charge=0; message[0]=0; message_until=0; }
  { static BYTE pl[0x1000]; *(float*)(pl+HOLD)=1.6f; enemy_count=2; watch_game(pl,1.4f); *(float*)(pl+HOLD)=0; *(float*)(pl+RELOAD_LEFT)=5; enemy_count=1; watch_game(pl,1.6f); *(float*)(pl+RELOAD_LEFT)=0; watch_game(pl,0); enemy_count=0; }
  /* Free Mode is unlocked before a menu is built */
  { BYTE *j=AT(0x5af40f); CHECK(show_free_in_vr()); CHECK(j[0]==0x90&&j[1]==0x90&&j[2]==0x68&&j[-7]==0x80); CHECK(!show_free_in_vr()); }
  { CHECK(connect_menu()); CHECK(real_build_menu==(void*)AT(BUILD_MENU)); for(i=0;i<4;i++){BYTE*call=AT(build_menu_calls[i]); CHECK(call+5+*(int*)(call+1)==(BYTE*)my_build_menu);} CHECK(!connect_menu());
    real_build_menu=fake_menu; GLOBAL(BYTE,FREE_UNLOCKED)=0; CHECK(((int(__thiscall*)(void*,int))my_build_menu)((void*)0x1234,77)==42); CHECK(built); }
  /* small cities get a place on the map; the game's own search has to find it */
  { static City towns[2]={{"tokyo",6,6,31480498,139.751389,35.685,1},{"klerksdorp",11,11,178928,26.666719,-26.852128,0}};
    CHECK(sizeof(City)==40); GLOBAL(City*,CITIES)=towns; GLOBAL(int,CITIES+4)=2; *(char**)(place_mem[0]+8)="universe"; *(char**)(place_mem[1]+8)="earth"; kids[0]=place_mem[1]; *(BYTE***)(place_mem[0]+0x74)=kids; *(int*)(place_mem[0]+0x78)=1;
    GLOBAL(BYTE*,PLACES)=place_mem[0]; GLOBAL(BYTE*,CURRENT_SCENE)=inner; GLOBAL(BYTE*,LAST_PLACE)=inner; add_place=fake_place; is_destroyed=fake_gone;
    /* the push: gets there bit by bit, then breaks the planet once; a planet that isn't on the map just breaks */
    { static BYTE pl[0x400]; static BYTE*one[1]; int oldt=GLOBAL(int,TYPE_PLANET),k; void*oldr=(void*)run_commands; List oldl=lists_o[13]; double h=0; one[0]=pl; GLOBAL(int,TYPE_PLANET)=13; lists_o[13].items=one; lists_o[13].count=1;
      *(const char**)(pl+8)="earth"; *(int*)(pl+PLANET_KIND)=1; do_break=fake_break; do_build=fake_build; builds=0; run_commands=fake_run; far_breaks=runs=0;
      { double was=0,most=0,step; for(k=1;k<=100;k++){ step=glide(k/100.)-glide((k-1)/100.); CHECK(step>0&&fabs(step-was)<.008); was=step; if(step>most) most=step; } CHECK(glide(.01)<most/5&&was<most/10&&glide(0)==0&&glide(1)==1); }
      /* two scenes: the planets' one, and one of the player's own that's turned and in metres */
      { static BYTE ps[0x700],in[0x700],subp[0x400],subi[0x400],man[0x1000]; static BYTE*sp[1]={subp},*si[1]={subi}; static List lp[200],li[200]; static List*tp[200],*ti[200]; BYTE*first=*(BYTE**)(GLOBAL(BYTE*,GAME)+0x7c); int sub=GLOBAL(int,TYPE_SUBSCENE),n; float*at=(float*)(man+0x194),sum[3],m[3],shot[3],mid[3]={100,0,0}; double*to=(double*)(subp+SUB_TO_INNER),*from=(double*)(subp+SUB_FROM_INNER);
        for(n=0;n<200;n++){ tp[n]=&lp[n]; ti[n]=&li[n]; } lp[sub].items=sp; li[sub].items=si; lp[sub].count=li[sub].count=1; lp[13].items=one; lp[13].count=1; lp[GLOBAL(int,0xa88d24)].items=one; lp[GLOBAL(int,0xa88d24)].count=1; *(List***)(ps+0x1c)=tp; *(List***)(in+0x1c)=ti; *(BYTE**)(GLOBAL(BYTE*,GAME)+0x7c)=ps;
        *(BYTE**)(subp+SUB_INNER)=in; *(BYTE**)(subi+SUB_OUTER)=ps; /* x -> y, y -> -x, 1e6 times as big */ to[1]=1e6; to[4]=-1e6; to[10]=1e6; from[4]=1e-6; from[1]=-1e-6; from[10]=1e-6;
        for(n=0;n<3;n++) *(float*)(pl+0x70+n*20)=2; memcpy(pl+0xa0,mid,12); *(float*)(pl+SIZE)=6.371f; ((float*)(ps+0x2e0))[0]=100; ((float*)(ps+0x2e0))[1]=7;
        { double v[3]={1,2,3}; CHECK(way_in(ps,in,v)&&v[0]==-2e6&&v[1]==1e6&&v[2]==3e6); CHECK(way_out(in,ps,v)&&fabs(v[0]-1)<1e-9&&fabs(v[1]-2)<1e-9&&fabs(v[2]-3)<1e-9); CHECK(!way_out(ps,in,v)); }
        /* shot down at a slant: the push goes back up along it, also when the scene changes on the way, and ends 4 radii from the middle */
        *(BYTE**)(man+PLAYER_SCENE)=in; shot[0]=.8f; shot[1]=-.6f; shot[2]=0; remember_shot(man,pl,shot); CHECK(shot_back.planet==pl&&fabs(shot_back.way[0]-.6)<1e-5&&fabs(shot_back.way[1]-.8)<1e-5);
        CHECK(push_then_break(pl)&&!far_breaks&&push.planet[0]&&push.size>6.37&&push.size<6.38); CHECK(!push_then_break(pl)); flashed=0; run_push(man); CHECK(!far_breaks&&push.planet[0]&&!flashed&&builds==1&&runs==0); push.start-=PUSH_TIME/4; run_push(man);
        CHECK(builds==2&&at[0]<-1e5&&at[1]>1e5&&fabs(at[0]/at[1]+.8/.6)<1e-3&&!memcmp(at,man+0xd10,12)&&!memcmp(at,man+0x36c,12)); sum[0]=at[1]*1e-6f; sum[1]=-at[0]*1e-6f; sum[2]=0;
        *(BYTE**)(man+PLAYER_SCENE)=ps; memset(at,0,12); push.start-=PUSH_TIME; run_push(man); CHECK(far_breaks==1&&!push.planet[0]&&!push.lost); for(n=0;n<3;n++) sum[n]+=at[n]; m[0]=sum[0]; m[1]=sum[1]+7; CHECK(fabs(sqrt(m[0]*m[0]+m[1]*m[1])-4*6.371)<.02&&fabs(sum[0]/sum[1]-.75)<.01); run_push(man); CHECK(far_breaks==1);
        /* another planet's shot doesn't count, a flat one still goes up a bit, from far away it's a short push */
        shot_back.planet=NULL; CHECK(push_then_break(pl)&&push.way[1]>.999f); push.planet[0]=0; shot_back.planet=pl; shot_back.way[0]=1; shot_back.way[1]=-.5f; CHECK(push_then_break(pl)&&push.way[1]>.05f&&push.way[0]>.9f); push.planet[0]=0;
        ((float*)(ps+0x2e0))[1]=900; CHECK(push_then_break(pl)&&fabs(push.far_-PUSH_LEAST*push.size)<1e-6); push.planet[0]=0;
        /* no way to the player's scene: it still breaks, he just stays */
        *(BYTE**)(man+PLAYER_SCENE)=man; memset(at,0,12); CHECK(push_then_break(pl)); push.start-=PUSH_TIME; run_push(man); CHECK(far_breaks==2&&at[0]==0&&at[1]==0&&push.lost==1);
        *(int*)(pl+PLANET_KIND)=4; CHECK(push_then_break(pl)&&far_breaks==3&&!push.planet[0]); *(int*)(pl+PLANET_KIND)=1; *(float*)(pl+SIZE)=0; CHECK(push_then_break(pl)&&far_breaks==4&&!push.planet[0]); shot_back.planet=NULL; *(BYTE**)(GLOBAL(BYTE*,GAME)+0x7c)=first; }
      place_mem[2][0]=0; *(int*)(place_mem[0]+0x78)=1; seen_scene=NULL; runs=0; breaking_until=0; do_break=break_from_space; do_build=build_ahead; CHECK(builds==2); run_commands=(void(*)(const char*))oldr; lists_o[13]=oldl; GLOBAL(int,TYPE_PLANET)=oldt; }
    CHECK(make_place("earth")&&!seen_scene); CHECK(!make_place("nowhere")&&!seen_scene); CHECK(make_place("klerksdorp")); CHECK(seen_scene==outer&&GLOBAL(BYTE*,CURRENT_SCENE)==inner&&GLOBAL(BYTE*,LAST_PLACE)==inner);
    CHECK(fabs(put[0]+0.7973)<.001&&fabs(put[1]+0.4517)<.001&&fabs(put[2]+0.4004)<.001); seen_scene=NULL; CHECK(make_place("klerksdorp")&&!seen_scene); check_map();
    /* planets: a spot on the side facing the Sun, once; nothing for one that's gone; the Sun itself works too */
    { static char mars[]="mars"; char nm[64]; BYTE*q=place_mem[2]; float*at=(float*)(place_mem[1]+0x20); *(char**)(place_mem[1]+8)=mars; at[0]=3000; at[1]=0; at[2]=4000; seen_scene=NULL;
      CHECK(make_planet_place("mars",nm,sizeof nm)&&!strcmp(nm,"go_mars")&&seen_scene==outer&&GLOBAL(BYTE*,CURRENT_SCENE)==inner&&GLOBAL(BYTE*,LAST_PLACE)==inner); CHECK(fabs(put[0]+.6)<.001&&fabs(put[1]-.3)<.001&&fabs(put[2]+.8)<.001);
      seen_scene=NULL; CHECK(make_planet_place("mars",nm,sizeof nm)&&!seen_scene); run_commands=fake_run; runs=0; strcpy(want_city,"@mars"); do_jobs(); CHECK(runs==1&&!want_city[0]);
      gone="mars"; CHECK(!make_planet_place("mars",nm,sizeof nm)&&!seen_scene); strcpy(want_city,"@mars"); do_jobs(); CHECK(runs==1&&strstr(message,"any more")); message[0]=0; gone="earth"; strcpy(want_city,"klerksdorp"); do_jobs(); CHECK(runs==1&&strstr(message,"any more")); gone="";
      *(const char**)(place_mem[1]+8)="sun_sun"; at[0]=at[2]=0; CHECK(make_planet_place("sun_sun",nm,sizeof nm)&&fabs(put[0]-.6)<.001); *(const char**)(place_mem[1]+8)="earth"; *(const char**)(q+8)="klerksdorp"; runs=0; order[0]=0; message[0]=0; message_until=0; }
    /* a random galaxy: never ours, never one that was moved off the map, a new place each time, and it's seen from outside */
    { static BYTE space[0x400],cloud[2][0x400],part_of[2][0x20]; static BYTE*spaces[1]={space}; static float near_ones[9]={0,0,0, 0,40,10, 5,100000,5},far_ones[6]={-52,-546,-267, 248,354,-435}; char nm[64]; int k,seen[3]={0},oldt=GLOBAL(int,TYPE_GALAXIES); List oldl=lists_o[13]; 
      const char**named=(const char**)(place_mem[2]+8),*was=*named; GLOBAL(int,TYPE_GALAXIES)=13; lists_o[13].items=spaces; lists_o[13].count=1; for(k=0;k<2;k++){ *(BYTE**)(space+0x238+k*4)=cloud[k]; *(BYTE**)(cloud[k]+0x294)=part_of[k]; *(float**)(cloud[k]+0x1c)=k?near_ones:far_ones; *(int*)(cloud[k]+0x20)=*(int*)(part_of[k]+0x10)=k?3:2; }
      seen_scene=NULL; for(k=0;k<300;k++){ float at[3]; CHECK(random_galaxy(at)); seen[at[0]==0&&at[1]==40?0:at[0]==-52&&at[1]==-546?1:at[0]==248?2:99]++; } CHECK(seen[0]>40&&seen[1]>40&&seen[2]>40);
      run_commands=fake_run; runs=0; order[0]=0; make_galaxy_place(nm,sizeof nm,0); CHECK(!strcmp(nm,"go_galaxy_0")&&seen_scene==outer&&GLOBAL(BYTE*,CURRENT_SCENE)==inner&&GLOBAL(BYTE*,LAST_PLACE)==inner); CHECK((put[0]==-4.5f&&put[1]==42&&put[2]==10)||(put[0]==-56.5f&&put[1]==-544)||(put[0]==243.5f&&put[1]==356));
      make_galaxy_place(nm,sizeof nm,0); CHECK(!strcmp(nm,"go_galaxy_1")); make_galaxy_place(nm,sizeof nm,1); CHECK(!strcmp(nm,"go_galaxy_2")&&((put[0]==-.08f&&put[1]==40.02f)||(put[0]==-52.08f)||(put[0]==247.92f))); strcpy(want_city,ANY_RINGED); do_jobs(); CHECK(runs==1&&trip_next==TRIP_STAR&&trip_ringed&&!want_city[0]); trip_next=0; runs=0; order[0]=0; strcpy(want_city,ANY_PLANET); do_jobs(); CHECK(runs==1&&trip_next==TRIP_STAR&&!trip_ringed&&!want_city[0]); trip_next=0; runs=0; order[0]=0;
      lists_o[13].count=0; strcpy(want_city,GALAXY); do_jobs(); CHECK(!runs&&!want_city[0]&&strstr(message,"find a galaxy")); message[0]=0; message_until=0; order[0]=0;
      lists_o[13]=oldl; GLOBAL(int,TYPE_GALAXIES)=oldt; *named=was; }
    { BYTE**mine=(BYTE**)((BYTE*)lists_o[GLOBAL(int,TYPE_SUBSCENE)].items[0]+SCENE_PLACE),*was=*mine; const char**named=(const char**)(place_mem[2]+8),*wn=*named; *named=NOWHERE; *mine=NULL; run_commands=look_run; went=0; { CHECK(nowhere()==place_mem[2]); CHECK(fill_places(NULL,place_mem[2])>=1&&*mine==place_mem[2]); CHECK(fill_places(place_mem[2],NULL)>=1&&!*mine); } strcpy(want_city,"earth"); do_jobs(); CHECK(went==1&&seen_place[0]==place_mem[2]&&!*mine&&!want_city[0]); *named=wn;
      /* from a scene that isn't on the map: first to the Milky Way, a second later to the city, and only once */
      run_commands=note_run; went=0; home_ok=1; strcpy(want_city,"earth"); do_jobs(); CHECK(went==1&&strstr(ran,"\"go_home\"")&&!strcmp(go_on.city,"earth")&&!want_city[0]);
      do_jobs(); CHECK(went==1); go_on.since-=HOME_WAIT; do_jobs(); CHECK(went==2&&strstr(ran,"\"earth\"")&&!go_on.city[0]&&!go_on.second); do_jobs(); CHECK(went==2);
      strcpy(want_city,"earth"); do_jobs(); CHECK(went==3&&go_on.city[0]); *mine=place_mem[1]; strcpy(want_city,"earth"); do_jobs(); CHECK(went==4&&strstr(ran,"\"earth\"")&&!go_on.city[0]); go_on.since-=HOME_WAIT; do_jobs(); CHECK(went==4); /* and from outside the galaxies, where every scene still has its name */
      { static BYTE away[0x1000]; BYTE*pp=GLOBAL(BYTE*,PLAYER); GLOBAL(BYTE*,PLAYER)=away; *(BYTE**)(away+0x610)=outer; strcpy(want_city,"earth"); do_jobs(); CHECK(went==5&&strstr(ran,"\"go_home\"")&&!strcmp(go_on.city,"earth")); go_on.since-=HOME_WAIT; do_jobs(); CHECK(went==6&&strstr(ran,"\"earth\"")&&!go_on.city[0]); GLOBAL(BYTE*,PLAYER)=pp; }
      home_ok=0; *named=wn; *mine=was; }
    run_commands=fake_run; strcpy(want_city,"klerksdorp"); do_jobs(); CHECK(runs==1&&!want_city[0]); runs=0; want_spawn=1; do_jobs(); CHECK(!strcmp(order+1,".S")&&!want_spawn); order[0]=0; enemy=1; want_spawn=3; do_jobs(); CHECK(!strcmp(order,".SSS")); order[0]=0; for(enemy=0;strcmp(enemies[enemy].name,"Delusion");enemy++); want_spawn=2; deep=0; do_jobs(); CHECK(!strcmp(order,".S")&&want_spawn==1); do_jobs(); CHECK(!strcmp(order,".S.S")&&!want_spawn); enemy=0; fighting=0; runs=0; want_clear=1; do_jobs(); CHECK(runs==1&&!want_clear); run_commands=run; clear_check=0; message_until=0; }
  /* the sea after a trip: a wrong one goes away and is made again, a good one and a real dive are left alone */
  { float good[4]={0,1,0,.5f},none[4]={0,1,0,FLT_MAX},old[4]={0,1,0,-9000},tilted[4]={.6f,.8f,0,0},up[3]={5,2283,-9},low[3]={5,-14,900};
    static BYTE pl[0x1000],water[0x1000],ball[0x400]; static BYTE*one[1]={water}; float*plane=(float*)(water+SEA_PLANE); List oldl=lists_i[12]; int oldt=GLOBAL(int,TYPE_SEA); BYTE*olds=GLOBAL(BYTE*,SEA);
    CHECK(!sea_is_wrong(good,up)&&!sea_is_wrong(good,low)&&!sea_is_wrong(none,up)&&sea_is_wrong(old,up)&&sea_is_wrong(old,low)&&sea_is_wrong(tilted,up)); { float inland[4]={0,1,0,1984},korla[4]={-.6210f,.5518f,.5567f,-2856042.5f},vegas[3]={-5457.4f,90,175.7f},there[3]={.9f,915.2f,-1.1f}; CHECK(!sea_is_wrong(inland,vegas)&&sea_is_wrong(korla,there)); }
    GLOBAL(int,TYPE_SEA)=12; GLOBAL(BYTE*,SEA)=water; lists_i[12].items=one; lists_i[12].count=1; *(BYTE**)(pl+0x610)=inner; *(BYTE**)(pl+NEAR_PLANET)=ball; *(const char**)(ball+8)="earth";
    memcpy(pl+0x194,low,12); memcpy(plane,good,16); pl[UNDER_WATER]=1; fix_sea(pl); CHECK(pl[UNDER_WATER]&&plane[3]==.5f&&!water[SEA_REBUILD]);
    *(BYTE**)(pl+GOING_TO)=ball; memcpy(plane,old,16); fix_sea(pl); CHECK(pl[UNDER_WATER]&&plane[3]==-9000); *(BYTE**)(pl+GOING_TO)=NULL;
    fix_sea(pl); CHECK(!pl[UNDER_WATER]&&plane[3]==FLT_MAX&&plane[1]==1&&water[SEA_REBUILD]==1);
    *(const char**)(ball+8)="mars"; memcpy(plane,old,16); water[SEA_REBUILD]=0; fix_sea(pl); CHECK(!water[SEA_REBUILD]);
    lists_i[12]=oldl; GLOBAL(int,TYPE_SEA)=oldt; GLOBAL(BYTE*,SEA)=olds; }
  /* charge */
  { float h=0,d=1/60.f; int n=0; while(h<=FULL_HOLD&&n<9999){h=charged(h,h+d,1);n++;} CHECK(n>=90&&n<=92); h=0;n=0; while(h<=FULL_HOLD&&n<9999){h=charged(h,h+d,3);n++;} CHECK(n>=30&&n<=31); h=0;n=0; while(h<=FULL_HOLD&&n<9999){h=charged(h,h+d,.25f);n++;} CHECK(n>=360&&n<=363); CHECK(charged(1.6f,0,3)==0); h=1.6f;n=0; while(h<=PLANET_HOLD&&n<9999){h=charged(h,h+d,50);n++;} CHECK(n>=168&&n<=174); h=1.6f;n=0; while(h<=PLANET_HOLD&&n<9999){h=charged(h,h+d,1);n++;} CHECK(n>=1700&&n<=1708); CHECK(charged(-1e30f,-1e30f,3)<0); }
  /* menu, city list and keys */
  /* the key list: up the first time, gone with the first key, and it doesn't come back */
  last_update=GetTickCount(); frame(); CHECK(!hid[PAD8]); CHECK(!help_seen&&!strstr(shown,"Break a planet")); GLOBAL(BYTE,FREE_MODE)=1; message_until=0; frame(); CHECK(hid[PAD8]&&hid[PAD0]); CHECK(strstr(shown,"Break a planet")&&strlen(shown)<900); tap(PAD0); CHECK(help_seen&&strstr(shown,"Up / Down: select")); tap(PAD0); CHECK(!shown[0]);
  help_seen=0; frame(); CHECK(shown[0]); help_since-=HELP_TIME+99; frame(); frame(); CHECK(help_seen&&!shown[0]);
  /* settings: there and back, closest number, junk ignored */
  { char a[512],b[512],line[64]; int i,old[COUNT(settings)],olde=enemy; for(i=0;i<COUNT(settings);i++) old[i]=*settings[i].to;
    strcpy(settings_path,"build/test.ini"); remove(settings_path); load_settings(); save_settings(1); { FILE*f=fopen(settings_path,"r"); CHECK(!f); if(f)fclose(f); }
    for(i=0;i<COUNT(settings);i++) *settings[i].to=settings[i].count-1-i%2; enemy=4; settings_text(a,sizeof a); CHECK(strlen(a)<540); save_settings(0); { FILE*f=fopen(settings_path,"r"); CHECK(!f); if(f)fclose(f); } save_settings(1);
    for(i=0;i<COUNT(settings);i++) *settings[i].to=0; enemy=0; help_seen=0; load_settings(); settings_text(b,sizeof b); CHECK(!strcmp(a,b)&&enemy==4&&help_seen==1);
    strcpy(line,"multishot=6"); read_setting(line); CHECK(shot_counts[shots]==5||shot_counts[shots]==7); strcpy(line,"multishot=4\r\n"); read_setting(line); CHECK(shot_counts[shots]==4); strcpy(line,"multishot=x"); read_setting(line); strcpy(line,"multishot=nan"); read_setting(line); strcpy(line,"multishot=-5"); read_setting(line); strcpy(line,"what=5"); read_setting(line); strcpy(line,"junk"); read_setting(line); CHECK(shot_counts[shots]==4);
    remove(settings_path); settings_path[0]=0; for(i=0;i<COUNT(settings);i++) *settings[i].to=old[i]; enemy=olde; find_settings(); CHECK(strstr(settings_path,"\\villain_sandbox.ini")); settings_path[0]=0; }
  CHECK(!shown[0]); tap(PAD0); CHECK(strstr(shown,"VILLAIN SANDBOX")); tap(PAD9); CHECK(strstr(shown,"< Shooter >  (2/19)")); tap(PAD7); tap(PAD7); CHECK(strstr(shown,"Mothership")); CHECK(hid[UP]&&hid[LEFT]&&!hid[0x11]); CHECK(strstr(shown,">  Megaton charge speed:  < x1 >  (normal)")); tap(RIGHT); CHECK(strstr(shown,"speed:  < x2 >")); for(i=0;i<20;i++)tap(RIGHT); CHECK(strstr(shown,"< x50 >")); for(i=0;i<20;i++)tap(LEFT); CHECK(strstr(shown,"< x0.25 >"));
  tap(DOWN); tap(LEFT); CHECK(strstr(shown,">  Megaton cooldown:  < 20 s >")&&strstr(shown,"    Heat vision cooldown:  < 45 s >  (normal)")); tap(DOWN); tap(LEFT); tap(LEFT); CHECK(strstr(shown,">  Heat vision cooldown:  < 10 s >")&&strstr(shown,"Megaton cooldown:  < 20 s >")); tap(DOWN); tap(RIGHT); CHECK(strstr(shown,">  Paralyze cooldown:  < 90 s >"));
  tap(DOWN); CHECK(strstr(shown,">  Multishot:  < 1 >  (normal)")); tap(LEFT); CHECK(shots==0); tap(RIGHT); CHECK(strstr(shown,">  Multishot:  < 2 >\n")); for(i=0;i<9;i++) tap(RIGHT); CHECK(strstr(shown,"Multishot:  < 9 >"));
  tap(DOWN); CHECK(strstr(shown,">  Multishot spread:  < 5 degrees >")); tap(RIGHT); CHECK(strstr(shown,"spread:  < 10 degrees >")); for(i=0;i<9;i++) tap(LEFT); CHECK(strstr(shown,"spread:  < 1 degree >")); shots=0; spread=3;
  tap(DOWN); CHECK(strstr(shown,">  Heat vision cuts planets in half:  < off >  (normal)")); tap(RIGHT); tap(RIGHT); CHECK(cut_planets==1&&strstr(shown,"in half:  < on >\n")); tap(LEFT); CHECK(!cut_planets);
  tap(DOWN); CHECK(strstr(shown,">  Heat vision cuts enemies in half:  < off >  (normal)")); tap(RIGHT); CHECK(cut_enemies==1&&!cut_planets&&strstr(shown,"enemies in half:  < on >\n")); tap(LEFT); CHECK(!cut_enemies);
  tap(DOWN); tap(RIGHT); CHECK(strstr(shown,">  Enemy:  < ")&&strstr(shown,"(1/19)")); tap(LEFT); CHECK(strstr(shown,"(19/19)")); { int*o[]={&war_team[0],&war_team[1],&war_size,&unseen,&war_ships,&war_launches},v[6]; for(i=0;i<6;i++){ v[i]=*o[i]; *o[i]=0; }
    tap(DOWN); CHECK(strstr(shown,">  Tweaked Mothership:  < on >")); tap(LEFT); CHECK(!tweaked); tap(RIGHT); CHECK(tweaked); tap(DOWN); CHECK(strstr(shown,">  Red team:  < Dasher >")); tap(RIGHT); CHECK(strstr(shown,"Red team:  < Saw >")&&strstr(shown,"Blue team:  < Dasher >")); tap(LEFT); tap(LEFT); CHECK(strstr(shown,"Red team:  < Disintegrator >")); tap(DOWN); tap(RIGHT); CHECK(strstr(shown,">  Blue team:  < Saw >")); tap(DOWN); tap(RIGHT); CHECK(strstr(shown,">  Enemies on each team:  < 3 >")); tap(DOWN); tap(RIGHT); CHECK(strstr(shown,">  Mothership for:  < red team >")); tap(LEFT); tap(LEFT); CHECK(strstr(shown,"< both teams >")); tap(DOWN); tap(RIGHT); CHECK(strstr(shown,">  Allies a Mothership launches:  < 3 >")); tap(DOWN); tap(DOWN); tap(RIGHT); CHECK(unseen==1&&strstr(shown,">  Invisible to enemies:  < on >")); tap(LEFT); CHECK(!unseen); tap(DOWN); CHECK(row==ROW_SPEED);
    for(i=0;i<6;i++) *o[i]=v[i]; } row=ROW_ENEMY; { int s=speed; tap(0x40); tap(0x3D); CHECK(s==speed&&reload[0]==5); }
  puts(shown); tap(PAD0); message_until=0; frame(); CHECK(!shown[0]); CHECK(!hid[UP]&&!hid[LEFT]); { int s=speed,q=row; tap(RIGHT); tap(DOWN); CHECK(s==speed&&q==row); }
  tap(PAD8); CHECK(want_spawn==1); tap(PAD5); CHECK(want_spawn==5); tap(KEY_K); CHECK(want_clear==1); want_spawn=want_clear=0;
  /* the city list comes out of the game's memory: biggest first, tidy names, odd ones left out */
  { static City towns[]={{"new york mills",14,14,3500,0,0,0},{NULL,0,0,9,0,0,0},{"cordoba_",8,8,300000,0,0,0},{"new york",8,8,8107916,0,0,0},{"bad|name",8,8,5,0,0,0},{"port-au-prince",14,14,1234750,0,0,0},{"santiago de cuba",16,16,555865,0,0,0}};
    City*o=GLOBAL(City*,CITIES); int oc=GLOBAL(int,CITIES+4); GLOBAL(City*,CITIES)=NULL; CHECK(!*city_lines()); GLOBAL(City*,CITIES)=towns; GLOBAL(int,CITIES+4)=COUNT(towns);
    CHECK(!strcmp(city_lines(),"new york|New York|\nport-au-prince|Port-Au-Prince|\nsantiago de cuba|Santiago de Cuba|\ncordoba_|Cordoba|\nnew york mills|New York Mills|\n")); GLOBAL(City*,CITIES)=o; GLOBAL(int,CITIES+4)=oc; }
  tap(PAD_DOT); CHECK(blocked&&strstr(shown,"GO TO A CITY")); { const char*w="new yor"; for(;*w;w++){for(i=0;i<(int)sizeof letters-1;i++)if(letters[i]==*w)break; tap(i);} } message_until=0; frame(); puts(shown); CHECK(strstr(shown,">  New York\n")); CHECK(!want_spawn&&!want_clear);
  tap(PAD9); CHECK(choice==(found_count>1)); tap(PAD7); tap(BACKSPACE); CHECK(!strcmp(typed,"new yo")); tap(ENTER); CHECK(!strcmp(want_city,"new york")&&!strcmp(message,"Welcome to New York")); CHECK(!typing&&!blocked); want_city[0]=0;
  tap(PAD_DOT); CHECK(strstr(shown,">  Random galaxy")&&strstr(shown,"    Random planet\n    Random ringed planet\n    Random city\n")&&!strstr(shown,"galaxy ()")&&strstr(shown,"    Sun (star)")&&strstr(shown,"Neptune (planet)")); { const char*w="gany"; for(;*w;w++){for(i=0;i<(int)sizeof letters-1;i++)if(letters[i]==*w)break; tap(i);} } CHECK(strstr(shown,">  Ganymede (moon)")); tap(ENTER); CHECK(!strcmp(want_city,"@ganimedes")); want_city[0]=0; message_until=0;
  { const char*w; int k,same=0; char before[64]=""; for(k=0;k<30;k++){ tap(PAD_DOT); tap(DOWN); tap(DOWN); tap(DOWN); CHECK(strstr(shown,">  Random city")); tap(ENTER); CHECK(want_city[0]&&want_city[0]!='@'&&!typing&&!strncmp(message,"Welcome to ",11)); for(w=city_lines();w&&*w&&(strncmp(w,want_city,strlen(want_city))||w[strlen(want_city)]!='|');w=strchr(w,'\n')+1); CHECK(w&&*w); same+=!strcmp(before,want_city); strcpy(before,want_city); want_city[0]=0; } CHECK(!same); message_until=0; }
  tap(PAD_DOT); tap(0x25); CHECK(!want_clear&&!strcmp(typed,"k")); tap(PAD0); CHECK(!typing&&!menu_open&&!blocked);
  /* hiding everything, and slow motion */
  { static BYTE man[0x1000]; float *f=&GLOBAL(float,0xa96e90); f[0]=f[1]=1; man[0x7d4]=1; message_until=0; CHECK(own_time(.016f)==.016f); tap(PAD1); CHECK(photo&&strstr(shown,"hidden")); run_photo(man); CHECK(!man[0x7d4]&&f[0]==1); photo_told=GetTickCount()-1; frame(); CHECK(!shown[0]); say("Planet breaker ready"); frame(); CHECK(!shown[0]);
    tap(PAD0); CHECK(menu_open&&strstr(shown,"Keypad 1: hide")); tap(PAD0); CHECK(!shown[0]); tap(PAD3); CHECK(strstr(shown,"x0.3")); run_photo(man); CHECK(f[0]==.3f&&f[1]==.3f); CHECK(fabsf(own_time(.0048f)-.016f)<1e-5f&&own_time(.09f)==.1f); f[0]=f[1]=1; CHECK(own_time(.016f)==.016f); run_photo(man); CHECK(f[0]==.3f);
    tap(PAD3); tap(PAD3); run_photo(man); CHECK(f[1]==.02f&&fabsf(own_time(.016f*.02f)-.016f)<1e-5f); tap(PAD3); CHECK(strstr(shown,"Normal speed")); run_photo(man); CHECK(f[0]==1&&f[1]==1&&!man[0x7d4]); tap(PAD1); run_photo(man); CHECK(!photo&&man[0x7d4]==1); tap(PAD3); tap(PAD1); run_photo(man); CHECK(f[0]==.3f); leave_free_mode(); CHECK(f[0]==1&&f[1]==1&&!photo&&!slow); man[0x7d4]=0; run_photo(man); CHECK(!man[0x7d4]); message_until=0; frame(); }
  /* the VR controllers: both sticks for the menu, and nothing from them while it's closed */
  { int s=speed,q=row; 
    #define VR(b) (vr_pad=(b),last_update=GetTickCount(),frame(),vr_pad=0,last_update=GetTickCount(),frame())
    row=ROW_SPEED; VR(VR_UP|VR_RIGHT); VR(VR_LOWER|VR_TRIGGER); VR(VR_UPPER); CHECK(speed==s&&row==ROW_SPEED&&!want_spawn&&!typing&&!menu_open&&!vr_off); VR(VR_BOTH_STICKS|VR_OTHER); CHECK(menu_open&&vr_off&&strstr(shown,"VR: sticks")); VR(VR_RIGHT); CHECK(speed==s+1); VR(VR_LEFT); CHECK(speed==s); VR(VR_DOWN); CHECK(row==ROW_SPEED+1); VR(VR_LOWER); CHECK(want_spawn==1); want_spawn=0;
    VR(VR_UPPER); CHECK(typing&&!menu_open&&vr_off&&strstr(shown,"VR: stick")); VR(VR_DOWN); CHECK(choice==1); VR(VR_UPPER); CHECK(!typing&&!vr_off&&!want_city[0]); VR(VR_BOTH_STICKS); VR(VR_UPPER); VR(VR_DOWN); VR(VR_TRIGGER); CHECK(!strcmp(want_city,ANY_PLANET)&&!typing&&!vr_off); want_city[0]=0; message_until=0; row=q; VR(VR_BOTH_STICKS); VR(VR_BOTH_STICKS); CHECK(!menu_open&&!vr_off); vr_seen=0; frame(); }
  lists_o[10].items=sub_items; lists_o[10].count=1; frame(); CHECK(!hid[PAD8]); CHECK(strstr(shown,"Free Mode")); lists_o[10].count=0;
  printf(fails?"%d FAILED\n":"MOD ALL OK\n",fails); 
  return fails; }
