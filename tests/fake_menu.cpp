// Test vise-menu.asi: uses the real VISE Menu extension registry.
#include "plugin_menu_registry.hpp"
using namespace vise_menu; static PluginMenuRegistry& R(){return global_plugin_menu_registry();}
#define X extern "C" __declspec(dllexport)
X const vise_menu_ext_v1* VISE_CALL vise_menu_get_ext_v1(void){return global_plugin_menu_ext_v1();}
X int t_click(const char*l){for(auto&s:R().snapshot_submenus())for(auto&i:R().snapshot_items(s.page_id))if(i.label==l)return R().invoke_action(i.handle);return 0;}
X const char* t_text(const char*l){static std::string o;o="none";for(auto&s:R().snapshot_submenus()){if(!std::strcmp(l,"title"))o=s.title;for(auto&i:R().snapshot_items(s.page_id))if(i.label==l)o=i.info_text;}return o.c_str();}
X void t_open(int v){R().set_menu_open(v!=0);}
X int t_rows(){return (int)R().item_count();}
// Test vise-menu.asi: uses the real VISE Menu extension registry.
extern "C" errno_t stub_dupenv(wchar_t**p,size_t*n,const wchar_t*){if(p)*p=nullptr;if(n)*n=0;return 1;}
extern "C" { decltype(&stub_dupenv) stub_dupenv_imp __asm__("__imp__wdupenv_s")=stub_dupenv; }
X int t_toggle(const char*l,int v){for(auto&s:R().snapshot_submenus())for(auto&i:R().snapshot_items(s.page_id))if(i.label==l)return R().invoke_toggle(i.handle,v!=0);return 0;}
