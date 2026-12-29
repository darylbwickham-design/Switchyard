#include "content.hpp"
#include "game_book.hpp"
#include "rts_behaviors.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
namespace fs=std::filesystem;
using namespace sy;

void require(bool ok,const std::string& error) {
    if (!ok) throw std::runtime_error(error);
}
struct Temp {
    fs::path root;
    Temp() {
        const auto n=std::chrono::steady_clock::now().time_since_epoch().count();
        root=fs::temp_directory_path()/("Switchyard Forge "+std::to_string(n));
        require(fs::create_directory(root),"Could not reserve a test folder.");
    }
    ~Temp() { std::error_code ec; fs::remove_all(root,ec); }
};
std::wstring quote(const fs::path& p) { return L"\""+p.wstring()+L"\""; }
void execute(const fs::path& exe, const std::wstring& args, bool success=true) {
    auto command=quote(exe)+L" "+args;
    STARTUPINFOW si{};
    si.cb=sizeof(si);
    PROCESS_INFORMATION pi{};
    require(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
                           nullptr,nullptr,&si,&pi)!=FALSE,"Could not run syforge.");
    CloseHandle(pi.hThread);
    auto result=WaitForSingleObject(pi.hProcess,25000);
    DWORD code=~DWORD{};
    if (result==WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess,&code);
    else {
        TerminateProcess(pi.hProcess,1);
        WaitForSingleObject(pi.hProcess,2000);
    }
    CloseHandle(pi.hProcess);
    require(result==WAIT_OBJECT_0 && code==(success?0u:1u),"Unexpected syforge result "+std::to_string(code));
}
std::string read_file(const fs::path& p) {
    std::ifstream in(p);
    require(in.good(),"Missing "+p.string());
    return {std::istreambuf_iterator<char>(in),{}};
}
std::string check_game(const fs::path& dir, bool mixed, bool packaged, const std::string& script) {
    std::string why;
    Campaign campaign;
    require(load_campaign(dir/(packaged?"campaign.sycampaign":"game.sycampaign"),campaign,why,packaged),why);
    require(validate_campaign_files(campaign,dir,why,packaged),why);
    require(campaign.plugins.empty() && campaign.missions.size()==(mixed?4u:1u),"Unexpected DLL dependency or chapter count.");
    for (const auto& entry : fs::recursive_directory_iterator(dir))
        require(entry.path().extension()!=".dll","Baked game contains an authoring DLL.");
    for (std::size_t i=0; i<campaign.missions.size(); ++i) {
        CampaignProject chapter;
        require(load_campaign_project(campaign,dir,campaign.missions[i].id,chapter,why),why);
        const auto& p=chapter.project;
        if (mixed && i<3) {
            require(p.scene && p.scene->mode==int(i)+1 && !p.scene->pieces.empty(),"Bad scene type or placements.");
            if (!i) require(p.scene->kinds[0].model==2682 && p.scene->kinds[1].cost==25,
                            "Lost object stats or model.");
        } else {
            require(p.skirmish && p.width==40 && p.height==24,"Missing strategy map.");
            const auto& d=*p.skirmish;
            const auto* air=rts::find_type(d,6);
            require(air && air->art==1636 && rts::is_air(air->behavior) &&
                    rts::behavior(air->behavior).weapon==rts::Weapon::chain,"Lost aircraft model or behavior.");
            require(d.goal.kind==2 && d.goal.amount==300 && d.deposits.size()==4 && d.starts.size()==12,
                    "Lost objective, ore, or deployments.");
            require(p.terrain[p.index({19,8})].tile==Tile::water && p.terrain[p.index({19,9})].tile==Tile::road,
                    "The painted bridge does not cross the river.");
        }
    }
    std::istringstream orders(script);
    std::ostringstream report;
    require(book::play_book(campaign,dir,orders,report,why),why);
    require(report.str().ends_with("campaign=victory\n"),"Baked game did not reach victory.");
    return report.str();
}
} // namespace

int wmain(int argc,wchar_t** argv) try {
    require(argc==3 || argc==4,"Expected paths to syforge and the example DLL, optionally Game.exe.");
    Temp work;
    const fs::path forge=fs::absolute(argv[1]);
    const auto dll=work.root/"Authoring plugin.dll";
    fs::copy_file(argv[2],dll);
    const auto solo=work.root/"Salt Delta";
    const auto mixed=work.root/"Amber Crossing";
    const auto invalid=work.root/"Invalid";
    const auto bake=L"bake "+quote(dll)+L" ";
    execute(forge,L"list "+quote(dll));
    execute(forge,bake+L"missing "+quote(invalid),false);
    require(!fs::exists(invalid),"Unknown template left a partial output.");
    execute(forge,bake+L"salt-delta "+quote(solo));
    const auto original=read_file(solo/"game.sycampaign");
    execute(forge,bake+L"amber-crossing "+quote(solo),false);
    require(read_file(solo/"game.sycampaign")==original,"Existing game was overwritten.");
    execute(forge,bake+L"amber-crossing "+quote(mixed));
    require(fs::remove(dll),"Could not remove the test DLL.");
    execute(forge,L"list "+quote(dll),false);
    check_game(solo,false,false,"level chapter1\nSWITCHYARD-SKIRMISH-TEST 1 until 300\nharvest 0 4 9 12\nfinish\n");
    const auto program=read_file(fs::path(__FILE__).parent_path().parent_path()/"sdk/examples/amber.orders");
    const auto result=check_game(mixed,true,false,program);
    if (argc==4) {
        Campaign manifest;
        std::string why;
        require(load_campaign(mixed/"game.sycampaign",manifest,why),why);
        const auto out=work.root/"Player folder";
        require(export_campaign(manifest,mixed,argv[3],out,why),why);
        const auto relocated=work.root/"Relocated";
        fs::rename(out,relocated);
        fs::rename(mixed,work.root/"Unused source");
        require(result==check_game(relocated,true,true,program),"Exported game behaved differently after relocation.");
    }
    std::cout<<"Both Forge templates reached victory without the authoring DLL.\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
