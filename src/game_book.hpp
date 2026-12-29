#pragma once
#include "campaign_flow.hpp"
#include "starter.hpp"
namespace sy::book {
inline constexpr const char* modes[]={"Base building","Party adventure","Settlement","Turn-based tactics","Mixed campaign","Custom rules","Original game"};
inline constexpr const char* titles[]={"Sunward Front","The Last Survey","River Charter","Cold Signal","The Meridian Passage","The Beacon Isles","Untitled game"};
StarterMap level(int mode,int stage);
bool create(const std::filesystem::path& folder,int mode,const std::string& title,std::string& error,int width=64,int height=48);
bool append(Campaign&,const std::filesystem::path& file,int mode,std::string& error,int width=64,int height=48);
bool share(Campaign&,const std::filesystem::path& file,const Project& source,std::string& error);
bool play_book(const Campaign&,const std::filesystem::path&,std::istream&,std::ostream&,std::string&);
}
