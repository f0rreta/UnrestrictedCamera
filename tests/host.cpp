// Loads the real UnrestrictedCamera.asi into a fake game: image, natives, hooks and VISE Menu.
#include <vise.hpp>
#include <vise_natives.hpp>
#include <windows.h>
#include "../src/photo_angle.hpp"
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
using P=std::uintptr_t; using u8=unsigned char;
static P image; static vise_tick_fn tick; static std::string logs; static int fails=0;
static bool cutscene=false,vehicle=false,natives=true,hooks=true; static uint32_t outfit=1,stamp=0x6AF783D4; static int interior=0; static float wet=0;
static float wall=-1; static int probes=0; static std::map<uint64_t,void*> detours;
template<class T> T& at(P a){return *reinterpret_cast<T*>(a);}
#define CHECK(x) do{ bool ok_=(x); std::printf("%s  %s\n",ok_?"ok  ":"FAIL",#x); if(!ok_)++fails; }while(0)
static void VISE_CALL h_log(void*,vise_log_level_t,vise_str_view_t m){std::string s(m.data,m.len);logs+=s+"\n";std::printf("      log: %s\n",s.c_str());}
static vise_status_t VISE_CALL h_tick(void*,vise_tick_fn f,void*,vise_handle_t*o){tick=f;*o={1,1};return VISE_OK;}
static vise_status_t VISE_CALL h_untick(void*,vise_handle_t){tick=nullptr;return VISE_OK;}
static vise_status_t VISE_CALL h_cap(void*,vise_str_view_t n,int32_t*o){*o=std::string(n.data,n.len)=="hooks"?hooks:natives;return VISE_OK;}
static vise_status_t VISE_CALL h_image(void*,vise_target_image_info_v1*i){i->base_address=image;i->coff_timestamp=stamp;return VISE_OK;}
static float ray[8];
static vise_status_t VISE_CALL h_native(void*,uint64_t h,vise_native_ctx_v1*c){
  c->return_count=1; uint64_t v=0; namespace n=vise::natives;
  if(h==n::PLAYER::PLAYER_PED_ID){c->return_count=2;c->returns[0]=5;c->returns[1]=6;return VISE_OK;}
  if(h==n::ANIMSCENE::_IS_CUTSCENE_PLAYING)v=cutscene; else if(h==n::PLAYER::_GET_PLAYER_CHARACTER_HASH)v=0xD058819F;
  else if(h==n::PERSCHAR::_GET_ACTIVE_PERSCHAR_OUTFIT_HASH){if(c->arg_count!=2||c->args[0]!=0xD058819F)return VISE_ERR_INVALID_ARG;v=outfit;}
  else if(h==n::PED::IS_PED_IN_ANY_VEHICLE)v=vehicle; else if(h==n::INTERIOR::GET_INTERIOR_FROM_ENTITY)v=(uint32_t)interior;
  else if(h==n::PED::_GET_PED_WETNESS_AMOUNT){uint32_t b;std::memcpy(&b,&wet,4);v=b;} 
  else if(h==n::ENTITY::GET_ENTITY_COORDS){c->return_count=2;float v3[4]={1000.f,-500.f,20.f,0};std::memcpy(c->returns,v3,16);return VISE_OK;}
  else if(h==n::PAD::GET_CONTROL_NORMAL)v=0;
  else if(h==n::SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE){if(c->arg_count!=8)return VISE_ERR_INVALID_ARG;std::memcpy(ray,c->args,32);++probes;v=77;}
  else if(h==n::SHAPETEST::GET_SHAPE_TEST_RESULT){if(c->arg_count!=6||c->args[0]!=77)return VISE_ERR_INVALID_ARG;v=2;float d[3],len=0;for(int i=0;i<3;++i){d[i]=ray[4+i]-ray[i];len+=d[i]*d[i];}len=std::sqrt(len);
    bool hit=wall>0&&wall<len;at<int>((P)c->args[1])=hit;if(hit)for(int i=0;i<3;++i)at<float>((P)c->args[2]+4*i)=ray[i]+d[i]/len*wall;}
  else return VISE_ERR_NOT_SUPPORTED;
  c->returns[0]=v; return VISE_OK;}
// The game's own functions, as described in the plugin.
static void game_setting(void*p){P s=(P)p;const void*src=at<uint32_t>(s+0x34)?at<void*>(s+0x38):at<void*>(s+0x10);std::memcpy(at<void*>(s+0x18),src,16);}
static u8 caps=0,locks=0; static void game_photo(void*d){if(at<P>(image+0x098C14E8)==(P)d)return;at<u8>((P)d+0x435)=caps;at<u8>((P)d+0x436)=locks;}
// The photo camera: circles the character, but a collision puts the angle back when `held`.
static u8 cam[0x1300]; static float gyaw=0,gpitch=0,gdist=1.5f,padx=0,pady=0; static bool held=false,jitter=false; static photo::Frame seen;
static const photo::Vec3 pivot{1000.f,-500.f,20.2f};
static photo::Frame made(float y,float p,float d){photo::Frame f{};photo::Vec3 fr{-std::sin(y)*std::cos(p),std::cos(y)*std::cos(p),std::sin(p)},ri{std::cos(y),std::sin(y),0};set(f.right,ri);set(f.front,fr);set(f.up,cross(ri,fr));set_world(f.pos,pivot-fr*d);return f;}
static void game_camera(void*c){std::memcpy(&seen,(u8*)c+0x20,64);static bool flip;flip=!flip;
  if(!held){gyaw-=padx*.02f;gpitch+=pady*.02f;} float shake=held&&jitter&&flip?.03f:0;
  auto f=made(gyaw-shake,gpitch,gdist);std::memcpy((u8*)c+0x20,&f,64);}
static photo::Frame shown(){photo::Frame f;std::memcpy(&f,cam+0x20,64);return f;}
static float yaw_of(const photo::Frame&f){return std::atan2(-f.front[0],f.front[1]);}
static float dist_of(const photo::Frame&f){auto v=photo::world(f.pos)-pivot;return std::sqrt(photo::dot(v,v));}
static bool aims(const photo::Frame&f){auto v=pivot-photo::world(f.pos);v=v*(1/std::sqrt(photo::dot(v,v)));return photo::dot(v,photo::get(f.front))>.9999f&&std::fabs(photo::dot(photo::get(f.right),photo::get(f.up)))<1e-3f;}
static vise_status_t VISE_CALL h_hook(void*,const vise_hook_desc_v1*d,vise_handle_t*o){
  if(d->size!=sizeof *d||!d->expected||!d->expected_len)return VISE_ERR_INVALID_ARG;
  if(std::memcmp((void*)(image+d->target_rva),d->expected,d->expected_len))return VISE_ERR_NOT_FOUND;
  *d->original=d->target_rva==0x300670?(void*)&game_setting:d->target_rva==0x03222D50?(void*)&game_camera:(void*)&game_photo;detours[d->target_rva]=d->detour;*o={(uint32_t)detours.size()+1,1};return VISE_OK;}
static void ticks(int n){for(int i=0;i<n;++i)tick(nullptr,1/30.0);}
static u8 orient[0x3000],director[0x600]; static float def_h[4]={-9,9,0,0},def_p[4]={-1.2f,1.2f,0,0},lim_h[4]={-.3f,.3f,0,0},lim_p[4]={-.1f,.1f,0,0},other_def[4]={5,6,7,8},other[4];
static u8 other_set[0x40];
static void setting(u8*s,float*d,float*over,void*target){at<void*>((P)s+0x10)=d;at<void*>((P)s+0x18)=target;at<uint32_t>((P)s+0x34)=over!=nullptr;at<void*>((P)s+0x38)=over;}
static float&H(int i){return at<float>((P)orient+0x1C10+4*i);} static float&V(int i){return at<float>((P)orient+0x1C20+4*i);}
static void frame(bool limited){auto f=(void(*)(void*))detours[0x300670];static u8 pitch[0x40];
  setting(orient+0x700,def_h,limited?lim_h:nullptr,orient+0x1C10);setting(pitch,def_p,limited?lim_p:nullptr,orient+0x1C20);setting(other_set,other_def,nullptr,other);
  f(orient+0x700);f(pitch);f(other_set);}
static void run(int n,bool limited){for(int i=0;i<n;++i){frame(limited);ticks(1);}frame(limited);}
static bool locked(){return H(0)==-.3f&&H(1)==.3f&&V(0)==-.1f;} static bool open_(){return H(0)==-3.2f&&H(1)==3.2f&&V(0)==-1.2f&&V(1)==1.2f;}
static void open_photo(){((void(*)(void*))detours[0x03223910])(director);}
int main(){
  image=(P)VirtualAlloc(nullptr,0x0B06D000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE); if(!image)return 9;
  const u8 a[]={0x8B,0x41,0x34,0x85,0xC0,0x74,0x28,0x48,0x8B,0x51,0x38},b[]={0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x58};
  std::memcpy((void*)(image+0x300670),a,sizeof a);std::memcpy((void*)(image+0x03223910),b,sizeof b);
  const u8 e[]={0x41,0x57,0x41,0x56,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x81,0xEC,0x30,0x01,0x00};std::memcpy((void*)(image+0x03222D50),e,sizeof e);
  auto pad=LoadLibraryW(L"xinput1_4.dll");auto t_stick=(void(*)(float,float))GetProcAddress(pad,"t_stick");CHECK(t_stick);if(!t_stick)return 9;
  vise_host_api_v1 api{};api.size=sizeof api;api.abi_major=VISE_ABI_MAJOR;api.abi_minor=VISE_ABI_MINOR;api.log=h_log;api.register_tick=h_tick;api.unregister_tick=h_untick;api.query_capability=h_cap;api.invoke_native=h_native;api.target_image=h_image;api.register_hook=h_hook;
  auto m=LoadLibraryW(L"vise-menu.asi"),p=LoadLibraryW(L"UnrestrictedCamera.asi");CHECK(m&&p);if(!m||!p)return 9;
  auto entry=(vise_status_t(VISE_CALL*)(const vise_host_api_v1*,vise_plugin_info_v1*))GetProcAddress(p,"vise_plugin_init");
  auto down=(void(VISE_CALL*)(const vise_host_api_v1*))GetProcAddress(p,"vise_plugin_shutdown");
  auto text=(const char*(*)(const char*))GetProcAddress(m,"t_text");auto flip=(int(*)(const char*,int))GetProcAddress(m,"t_toggle");auto rows=(int(*)())GetProcAddress(m,"t_rows");
  CHECK(entry&&down&&text&&flip&&rows);if(!entry||!down)return 9;
  vise_plugin_info_v1 info{};info.size=sizeof info;
  stamp=1;CHECK(entry(&api,&info)==VISE_ERR_NOT_SUPPORTED);stamp=0x6AF783D4;
  hooks=false;CHECK(entry(&api,&info)==VISE_ERR_NOT_SUPPORTED);hooks=true;
  CHECK(entry(&api,&info)==VISE_OK);CHECK(detours.size()==3&&tick);
  ticks(2);CHECK(rows()==4);CHECK(!std::strcmp(text("title"),"UnrestrictedCamera"));CHECK(!std::strcmp(text("Shower"),"Waiting for a shower"));
  // Limits outside a shower stay (refuelling, phone).
  run(60,true);CHECK(locked());
  // Shower by outfit: starts and ends by itself.
  outfit=0xA714BF1A;run(8,true);CHECK(open_());CHECK(!std::strcmp(text("Shower"),"Shower detected, camera unlocked"));
  CHECK(other[0]==5&&other[3]==8);
  outfit=1;run(5,true);CHECK(open_());run(30,true);CHECK(locked());run(20,false);CHECK(H(0)==-9&&V(0)==-1.2f);
  // Shower with another outfit.
  interior=7;wet=.5f;run(20,false);CHECK(H(0)==-9);run(8,true);CHECK(open_());run(60,true);CHECK(open_());
  vehicle=true;run(40,true);CHECK(locked());vehicle=false;interior=0;run(40,true);CHECK(locked());interior=7;wet=0;run(40,true);CHECK(locked());
  // Cutscene, menu toggle.
  outfit=0xA714BF1A;cutscene=true;run(40,true);CHECK(locked());cutscene=false;run(8,true);CHECK(open_());
  flip("Shower Camera",0);run(2,true);CHECK(locked());CHECK(!std::strcmp(text("Shower"),"Off"));
  CHECK(GetPrivateProfileIntA("UnrestrictedCamera","ShowerCamera",9,".\\UnrestrictedCamera.ini")==0);
  flip("Shower Camera",1);run(8,true);CHECK(open_());
  natives=false;run(2,true);CHECK(locked());natives=true;outfit=1;
  // Photo mode.
  u8&src=director[0x434],&c=director[0x435],&l=director[0x436];P fl=image+0x0A02CF1C;
  caps=0x82;locks=3;src=0x12;at<u8>(fl)=0;open_photo();CHECK(c==0x82&&l==3);
  at<u8>(fl)=0x20;open_photo();CHECK(c==0x44&&l==0);ticks(1);CHECK(logs.find("photo mode settings unlocked (game state 128203)")!=logs.npos);
  src=0x42;open_photo();CHECK(c==0x44&&l==0);
  src=0x82;open_photo();CHECK(c==0x82&&l==3);src=0x22;open_photo();CHECK(c==0x82);src=0x10;open_photo();CHECK(c==0x82);
  src=0x12;at<u8>(fl)=0x30;open_photo();CHECK(c==0x82);at<u8>(fl)=0x20;
  at<P>(image+0x098C14E8)=(P)director;c=0x4C;open_photo();CHECK(c==0x4C);at<P>(image+0x098C14E8)=0;
  flip("Photo Mode Settings",0);open_photo();CHECK(c==0x82&&l==3);flip("Photo Mode Settings",1);
  ticks(1);caps=0x44;locks=0;auto before=logs;open_photo();ticks(2);CHECK(c==0x44&&logs==before);
  // Turning the photo camera.
  at<P>(image+0x098C14C8)=(P)director;at<void*>((P)director+0x2D0)=cam;src=0x12;at<u8>(fl)=0x20;
  auto stick=[&](float x,float y){padx=x;pady=y;t_stick(x,y);};
  auto film=[&](int frames,bool ticking=true){float biggest=0;for(int i=0;i<frames;++i){float before=yaw_of(shown());open_photo();((void(*)(void*))detours[0x03222D50])(cam);if(ticking)ticks(1);Sleep(8);if(i)biggest=std::max(biggest,std::fabs(photo::wrap(yaw_of(shown())-before)));}return biggest;};
  auto same=[&]{auto f=made(gyaw,gpitch,gdist),g=shown();return !std::memcmp(&f,&g,64);};
  film(5);CHECK(same());stick(1,.3f);film(40);CHECK(same());CHECK(gyaw<-.5f);
  held=true;float start=yaw_of(shown());film(12,true);stick(1,0);float jump=film(150);
  float turned=photo::wrap(yaw_of(shown())-start);std::printf("      turned %.2f, biggest step %.3f, probes %d\n",turned,jump,probes);
  CHECK(std::fabs(turned)>.8f);CHECK(jump<.17f);CHECK(aims(shown()));CHECK(std::fabs(dist_of(shown())-1.5f)<.02f);CHECK(probes>10);
  {auto f=made(gyaw,gpitch,gdist);CHECK(!std::memcmp(&seen,&f,64));}
  CHECK(logs.find("turning it around the character")!=logs.npos);
  stick(0,0);film(3);float rest=yaw_of(shown());film(30);CHECK(std::fabs(yaw_of(shown())-rest)<1e-4f);
  wall=.8f;film(6);CHECK(std::fabs(dist_of(shown())-.68f)<.02f&&aims(shown()));wall=.1f;film(6);CHECK(std::fabs(dist_of(shown())-.35f)<.02f);wall=-1;film(3);CHECK(dist_of(shown())<1.4f);film(120);CHECK(std::fabs(dist_of(shown())-1.5f)<.05f);
  stick(0,1);film(260);CHECK(photo::get(shown().front).z>.9f&&photo::get(shown().front).z<.99f);CHECK(aims(shown()));
  l=8;locks=0;((void(*)(void*))detours[0x03223910])(director);((void(*)(void*))detours[0x03222D50])(cam);stick(0,0);film(2);CHECK(same());
  // The camera shakes against the wall instead of standing still.
  jitter=true;stick(-1,0);start=yaw_of(shown());film(100);CHECK(std::fabs(photo::wrap(yaw_of(shown())-start))>.5f);jitter=false;
  // Closing and opening photo mode starts again; so does switching the toggle off.
  at<u8>(fl)=0;open_photo();at<u8>(fl)=0x20;stick(0,0);film(2);CHECK(same());
  stick(1,0);film(60);CHECK(!same());flip("Photo Mode Settings",0);film(2);CHECK(same());flip("Photo Mode Settings",1);
  // Cutscenes and cameras of other screens are left alone.
  src=0x82;film(60);CHECK(same());src=0x12;at<void*>((P)director+0x2D0)=orient;film(60);CHECK(same());
  stick(0,0);held=false;at<u8>(fl)=0;open_photo();
  outfit=0xA714BF1A;run(8,true);CHECK(open_());
  down(&api);CHECK(!tick&&rows()==0);frame(true);CHECK(locked());caps=0x82;open_photo();CHECK(c==0x82);
  // One hook refused: the other feature still works.
  detours.clear();at<u8>(image+0x03223910)=0xE9;vise_plugin_info_v1 again{};again.size=sizeof again;CHECK(entry(&api,&again)==VISE_OK);
  ticks(2);CHECK(!std::strcmp(text("Photo Mode"),"Not available, see vise.log"));run(8,true);CHECK(open_());down(&api);
  std::printf("%d failures\n",fails);return fails!=0;}
