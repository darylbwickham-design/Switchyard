#pragma once
#include "game_book.hpp"
#include "view_win.hpp"
#include "campaign_win.hpp"

namespace sy {
bool edit_objective(HWND,const Project&,rts::Definition&);
bool edit_scene(HWND,Project&,const SceneLook&);
void draw_scene(HDC,RECT,const Project&,const realm::Scene&,const WorldView&,const Camera&,int selected=-1,bool markers=true);
void story_preview(HDC,RECT,const Project&,const SceneLook&,int selected=0);
std::optional<bool> play_scene(HWND,const Project&,const SceneLook&,realm::CampaignMemory* memory=nullptr);
std::optional<std::string> ask_address(HWND);
std::filesystem::path browse_game(HWND, Campaign&,std::filesystem::path&,
        const std::filesystem::path& opened,CampaignExport,CampaignPlaytest);
void scene_preview(HDC,RECT,const Project&,const SceneLook&,realm::Session&,int choice=1,bool editing=false);
void book_preview(HDC,RECT,const Campaign&,const std::filesystem::path&,int selected=0);
}
