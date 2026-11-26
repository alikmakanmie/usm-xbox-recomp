#pragma once
#include <array>
#include <cstdint>
#include <vector>
namespace gpu {
// NV097 hardware instruction RAM; upload cursor is in four-dword instructions.
struct Nv2aProgram {
 std::array<uint32_t,136*4> words{};
 std::array<bool,136*4> valid{};
 uint32_t cursor=0,start=0;
 bool Apply(uint32_t method,uint32_t value) {
  if(method==0x1E9C) { cursor=value<136?value*4:544; return true; }
  if(method==0x1EA0) { start=value; return true; }
  if(method<0xB00||method>=0xB80||(method&3))return false;
  if(cursor<words.size()){words[cursor]=value;valid[cursor++]=true;}
  return true;
 }
 std::vector<uint32_t> Program() const {
  if(start>=136)return {};
  for(uint32_t n=start*4;n<words.size();n+=4){
   for(unsigned c=0;c<4;++c)if(!valid[n+c])return {};
   if(words[n+3]&1)return {words.begin()+start*4,words.begin()+n+4};
  }
  return {};
 }
};
}
