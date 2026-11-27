#include "../src/iso_core.h"
#include <iostream>
#include <cassert>
#include <random>
using namespace tvx;
static void wr(const fs::path& p, size_t n, unsigned seed){ std::mt19937 g(seed); std::ofstream o(p, std::ios::binary); std::vector<char> b(n); for(auto&c:b)c=(char)g(); o.write(b.data(),n);} 
static bool same(const fs::path&a,const fs::path&b){ std::ifstream x(a,std::ios::binary),y(b,std::ios::binary); std::string s((std::istreambuf_iterator<char>(x)),{}),t((std::istreambuf_iterator<char>(y)),{}); return s==t; }
int main(){
  fs::remove_all("/tmp/tvx"); fs::create_directories("/tmp/tvx/src/sub/deep dir"); fs::create_directories("/tmp/tvx/src/empty");
  wr("/tmp/tvx/src/a.txt",1000,1); wr("/tmp/tvx/src/sub/big.bin",5*1024*1024+17,2); wr("/tmp/tvx/src/sub/deep dir/Long File Name With Spaces.and.dots.dat",2048,3);
  wr("/tmp/tvx/src/zero.dat",0,4); wr("/tmp/tvx/src/UPPER.TXT",5,5); wr("/tmp/tvx/src/upper.txt.bak",7,6); wr("/tmp/tvx/src/isolinux.bin",40000,7); wr("/tmp/tvx/efi.img",1474560,8);
  std::wstring err;
  Image im; im.vol.label=L"TEST DISC";
  Node* r=im.root();
  assert(im.addPath(r,"/tmp/tvx/src/a.txt",err)); assert(im.addPath(r,"/tmp/tvx/src/sub",err)); assert(im.addPath(r,"/tmp/tvx/src/empty",err));
  assert(im.addPath(r,"/tmp/tvx/src/zero.dat",err)); assert(im.addPath(r,"/tmp/tvx/src/UPPER.TXT",err)); assert(im.addPath(r,"/tmp/tvx/src/upper.txt.bak",err));
  Node* il=im.addPath(r,"/tmp/tvx/src/isolinux.bin",err); im.setBoot(im.bios,il); im.bios.infoTable=true; im.bios.loadSectors=4;
  assert(im.setBootFromDisk(im.efi,"/tmp/tvx/efi.img",err));
  uint64_t last=0; bool ok=im.save("/tmp/tvx/out.iso",err,[&](uint64_t d,uint64_t){last=d;return true;});
  if(!ok){std::wcerr<<err<<L"\n";return 1;}
  std::cout<<"saved, progress="<<last<<" size="<<fs::file_size("/tmp/tvx/out.iso")<<"\n";
  Image b; if(!b.open("/tmp/tvx/out.iso",err)){std::wcerr<<err<<L"\n";return 2;}
  Stats s=b.stats(); std::cout<<"files="<<s.files<<" dirs="<<s.dirs<<" bytes="<<s.bytes<<" label="<<wToUtf8(b.vol.label)<<" joliet="<<b.joliet<<"\n";
  assert(b.bios.active() && b.bios.infoTable && b.bios.loadSectors==4); std::cout<<"bios boot node: "<<wToUtf8(b.bios.node->name)<<"\n";
  assert(b.efi.active() && b.efi.owned && b.efi.node->size>=1474560); std::cout<<"efi hidden image preserved, size="<<b.efi.node->size<<"\n";
  fs::remove_all("/tmp/tvx/ex"); fs::create_directories("/tmp/tvx/ex");
  assert(b.extract(b.root(),"/tmp/tvx/ex",err,nullptr));
  for(auto f:{"a.txt","sub/big.bin","sub/deep dir/Long File Name With Spaces.and.dots.dat","zero.dat","UPPER.TXT","upper.txt.bak"}){ bool e=same(fs::path("/tmp/tvx/src")/f, fs::path("/tmp/tvx/ex")/f); std::cout<<(e?"OK  ":"BAD ")<<f<<"\n"; if(!e) return 3; }
  assert(fs::is_directory("/tmp/tvx/ex/empty"));
  // re-save the opened image after edit (rename + delete + add), re-open, verify
  Node* t=b.root()->find(L"a.txt"); assert(b.rename(t,L"renamed.txt",err)); b.remove(b.root()->find(L"zero.dat"));
  assert(b.save("/tmp/tvx/out2.iso",err,nullptr)); Image c; assert(c.open("/tmp/tvx/out2.iso",err));
  assert(c.efi.active() && c.efi.node->size==b.efi.node->size); assert(c.root()->find(L"renamed.txt") && !c.root()->find(L"zero.dat") && c.bios.active() && c.bios.infoTable);
  fs::remove_all("/tmp/tvx/ex2"); fs::create_directories("/tmp/tvx/ex2"); assert(c.extract(c.root(),"/tmp/tvx/ex2",err,nullptr));
  assert(same("/tmp/tvx/src/a.txt","/tmp/tvx/ex2/renamed.txt")); assert(same("/tmp/tvx/src/sub/big.bin","/tmp/tvx/ex2/sub/big.bin"));
  std::cout<<"resave OK\n";
  // joliet off
  Image d; d.joliet=false; d.addPath(d.root(),"/tmp/tvx/src/a.txt",err); assert(d.save("/tmp/tvx/nojol.iso",err,nullptr)); Image e; assert(e.open("/tmp/tvx/nojol.iso",err)); assert(e.root()->find(L"A.TXT")); std::cout<<"iso-only OK\n";
  return 0; }
