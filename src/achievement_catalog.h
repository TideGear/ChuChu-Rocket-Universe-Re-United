// The game's 37 achievements and their medals, shared by the Windows (achievements.cpp) and Android (android_rt/rt_plugins.cpp) stores.
#pragma once
#include "achievements.h"
#include <string>

struct AchDef {
  const char* key;
  const char* raw_id;        // exact id string sent by ChuChuAchievement (incl. Crown/Kapu DESC quirk)
  int32_t title_hash;        // Hardlight.Enums.Strings
  int32_t desc_hash;         // Hardlight.Enums.Strings
  const char* fallback_title;
  const char* fallback_desc;
};

inline const AchDef kCatalog[] = {
  {"TUTORIAL_COMPLETE", "grp.arcadeFTUX.ACHIEVEMENT_TITLE_TUTORIAL_COMPLETE", 451583751, -93111680, "Lift Off!", "Get a ChuChu to the rocket."},
  {"CONSTELLATION_COMPLETE_SPACE_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_SPACE_1", 1702296027, -847062212, "Chutorial Complete!", "Complete the ChuChu Constellation"},
  {"CONSTELLATION_PERFECT_SPACE_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_SPACE_1", 40226371, -1852277522, "Smoushed It!", "Perfect the ChuChu Constellation"},
  {"CONSTELLATION_COMPLETE_SPACE_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_SPACE_2", -58742687, 1418431110, "Hardly Rocket Science", "Complete the Rocket Constellation"},
  {"CONSTELLATION_PERFECT_SPACE_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_SPACE_2", -1687379975, 143732052, "Blast Off!", "Perfect the Rocket Constellation"},
  {"CONSTELLATION_COMPLETE_SPACE_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_SPACE_3", -1955030793, 596425232, "Cheesy Peasy", "Complete the Cheese Constellation"},
  {"CONSTELLATION_PERFECT_SPACE_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_SPACE_3", -328487057, 2140544450, "Cheesy Does It!", "Perfect the Cheese Constellation"},
  {"CONSTELLATION_COMPLETE_FOOD_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_FOOD_1", -2009310944, 465693581, "Let them eat Cake", "Complete the Cake Constellation"},
  {"CONSTELLATION_PERFECT_FOOD_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_FOOD_1", 1178668475, -1307820746, "Have your cake and eat it.", "Perfect the Cake Constellation"},
  {"CONSTELLATION_COMPLETE_FOOD_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_FOOD_2", 288688282, -2100774345, "Getting Fruity", "Complete the Fruit Constellation"},
  {"CONSTELLATION_PERFECT_FOOD_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_FOOD_2", -548905983, 721775756, "How do you like them apples?", "Perfect the Fruit Constellation"},
  {"CONSTELLATION_COMPLETE_FOOD_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_FOOD_3", 1714567180, -170947935, "Brain Freeze", "Complete the Ice Cream Constellation"},
  {"CONSTELLATION_PERFECT_FOOD_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_FOOD_3", -1471189865, 1543658522, "Cream of the Crop", "Perfect the Ice Cream Constellation"},
  {"CONSTELLATION_COMPLETE_BEACH_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_BEACH_1", -14913830, 1474841661, "Papa Don't Beach", "Complete the Shoreside Constellation"},
  {"CONSTELLATION_PERFECT_BEACH_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_BEACH_1", -1743824574, 200469487, "Beachy Keen", "Perfect the Shoreside Constellation"},
  {"CONSTELLATION_COMPLETE_BEACH_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_BEACH_2", 1712668512, -824107641, "Drop in the Ocean", "Complete the Deep Dive Constellation"},
  {"CONSTELLATION_PERFECT_BEACH_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_BEACH_2", 17172728, -1828996523, "Down where it's wetter", "Perfect the Deep Dive Constellation"},
  {"CONSTELLATION_COMPLETE_BEACH_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_BEACH_3", 286396406, -1176097519, "Shiver me timbers!", "Complete the Pirate Constellation"},
  {"CONSTELLATION_PERFECT_BEACH_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_BEACH_3", 1979791470, -436434237, "Climbing the Cor-pirate ladder", "Perfect the Pirate Constellation"},
  {"CONSTELLATION_COMPLETE_RETRO_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_RETRO_1", -584528743, 1977413246, "Pinhead", "Complete Pinball Constellation"},
  {"CONSTELLATION_PERFECT_RETRO_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_RETRO_1", -1170474239, 700860844, "Wizard", "Perfect Pinball Constellation"},
  {"CONSTELLATION_COMPLETE_RETRO_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_RETRO_2", 1143053603, -321536060, "Gone Phishing", "Complete VR Constellation"},
  {"CONSTELLATION_PERFECT_RETRO_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_RETRO_2", 590523067, -1328605162, "Bio Digital Jazz, Man!", "Perfect VR Constellation"},
  {"CONSTELLATION_COMPLETE_RETRO_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_RETRO_3", 858172853, -1680699566, "Bit by Bit", "Complete Retro Constellation"},
  {"CONSTELLATION_PERFECT_RETRO_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_RETRO_3", 1412799021, -943183744, "Taking a Whole Byte", "Perfect Retro Constellation"},
  {"CONSTELLATION_COMPLETE_MIXED_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_MIXED_1", 1058508035, -1746685980, "You win or you\xe2\x80\xa6", "Complete UFO Constellation"},
  {"CONSTELLATION_PERFECT_MIXED_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_MIXED_1", 1476704923, -872871882, "Oh, I guess you won.", "Perfect UFO Constellation"},
  {"CONSTELLATION_COMPLETE_MIXED_3", "grp.ACHIEVEMENT_DESC_CONSTELLATION_COMPLETE_MIXED_3", -786830289, 2045628104, "Royal Flush", "Complete Crown Constellation"},
  {"CONSTELLATION_PERFECT_MIXED_3", "grp.ACHIEVEMENT_DESC_CONSTELLATION_PERFECT_MIXED_3", -1240802377, 636971290, "Receding Heir line", "Perfect Crown Constellation"},
  {"CONSTELLATION_COMPLETE_MIXED_4", "grp.ACHIEVEMENT_DESC_CONSTELLATION_COMPLETE_MIXED_4", 1333623180, -410428565, "The Cat's Meow", "Complete the KapuKapu Constellation"},
  {"CONSTELLATION_PERFECT_MIXED_4", "grp.ACHIEVEMENT_DESC_CONSTELLATION_PERFECT_MIXED_4", 678317588, -1147929415, "The Cat's Pyjamas", "Perfect the KapuKapu Constellation"},
  {"CONSTELLATION_COMPLETE_SPORTS_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_SPORTS_1", 1039215978, 53980819, "You miss 100% of the shots you don\xe2\x80\x99t take.", "Complete League Constellation"},
  {"CONSTELLATION_PERFECT_SPORTS_1", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_SPORTS_1", -1019075285, 1807091660, "If you can\xe2\x80\x99t outplay them, outwork them.", "Perfect League Constellation"},
  {"CONSTELLATION_COMPLETE_SPORTS_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_SPORTS_2", -1527218992, -1707147479, "Float like a Butterfly", "Complete Division Constellation"},
  {"CONSTELLATION_PERFECT_SPORTS_2", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_SPORTS_2", 1514894481, -222341514, "Sting like a Brie.", "Perfect Division Constellation"},
  {"CONSTELLATION_COMPLETE_SPORTS_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_COMPLETE_SPORTS_3", -738243514, -314978369, "They think it's all over\xe2\x80\xa6", "Complete Champions Constellation"},
  {"CONSTELLATION_PERFECT_SPORTS_3", "grp.ACHIEVEMENT_TITLE_CONSTELLATION_PERFECT_SPORTS_3", 759972871, -2051512608, "It is now!", "Perfect Champions Constellation"},
};

// The symbols on the original medals.
inline const char* const kSymbols[][2] = {
  {"SPACE_1", "constellation_chu_back"}, {"SPACE_2", "constellation_rocket_back"}, {"SPACE_3", "constellation_cheese_back"},
  {"FOOD_1", "constellation_cake_back"}, {"FOOD_2", "constellation_apple_back"}, {"FOOD_3", "constellation_icecream_back"},
  {"BEACH_1", "constellation_anchor_back"}, {"BEACH_2", "constellation_crab_back"}, {"BEACH_3", "constellation_palm_back"},
  {"RETRO_1", "constellation_joystick_back"}, {"RETRO_2", "constellation_arcade_back"}, {"RETRO_3", "constellation_tv_back"},
  {"MIXED_1", "constellation_ufo_back"}, {"MIXED_3", "constellation_crown_back"}, {"MIXED_4", "constellation_kapu_back"},
  {"SPORTS_1", "constellation_football_back"}, {"SPORTS_2", "constellation_tennis_back"}, {"SPORTS_3", "constellation_trophy_back"},
};

inline constexpr int kCatalogCount = (int)(sizeof(kCatalog) / sizeof(kCatalog[0]));

// Row i of the Achievements page.
inline AchRow ach_row(int i, bool unlocked, int64_t unlocked_at) {
  std::string key = kCatalog[i].key;
  AchRow r{kCatalog[i].title_hash, kCatalog[i].desc_hash, unlocked, unlocked_at, "constellation_rocket_back", true, true};
  for (auto& s : kSymbols) if (key.ends_with(s[0])) r.symbol = s[1], r.gold = key.find("PERFECT") != std::string::npos, r.lift_off = false;
  return r;
}
