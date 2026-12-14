#include "Arduino.h"
#include "WiFi.h"
#include "Update.h"
#include "HTTPClient.h"
#include "ESPmDNS.h"
GhMock gm; HardwareSerial Serial, Serial1, Serial2; EspStub ESP; WiFiClass WiFi; UpdateClass Update; MDNSClass MDNS; TaskFunction_t g_task=nullptr;
uint16_t FB[480*320]; long fbPush=0;
static unsigned long T=1000; static bool autoAdv=false; unsigned long millis(){ if(autoAdv) T+=3; return T;}
void delay(int ms){T+=ms;} void delayMicroseconds(int){}
unsigned long esp_random(){return 12345;} void randomSeed(unsigned long){} long random(long a,long b){ static unsigned long s=7; s=s*1103515245+12345; return a+(long)((s>>8)%(unsigned long)(b-a)); }
static uint32_t pressed=0; static bool b1=false,b2=false; static int idx=0; static int lastClk=0, lastLatch=1;
static const uint8_t B2S[16]={1,2,3,4,5,6,0,0,7,8,9,10,11,12,0,0};
static uint16_t word(int board){ uint16_t w=0; for(int b=0;b<16;b++) if(B2S[b]){int sw=B2S[b]+(board?12:0); if(pressed&(1u<<(sw-1))) w|=1<<b;} return (uint16_t)~w; }
void pinMode(int,int){}
void digitalWrite(int p,int v){ if(p==26){ if(v==1&&lastLatch==0) idx=0; lastLatch=v;} if(p==25){ if(v==1&&lastClk==0) idx++; lastClk=v;} }
int digitalRead(int p){ if(p==34) return (word(0)>>(15-idx))&1; if(p==35) return (word(1)>>(15-idx))&1; if(p==32) return b1?0:1; if(p==13) return b2?0:1; return 1; }
#include <vector>
#include <fstream>
#include "pedalboard.ino"
static int fails=0;
#define CHECK(c) do{ if(!(c)){printf("FAIL line %d: %s\n",__LINE__,#c); fails++;} }while(0)
static void shot(const char*name){ FILE*f=fopen(name,"wb"); fprintf(f,"P6\n480 320\n255\n"); for(int i=0;i<480*320;i++){ uint16_t c=FB[i]; unsigned r=(c>>11)&31,g=(c>>5)&63,b=c&31; fputc(r*255/31,f);fputc(g*255/63,f);fputc(b*255/31,f);} fclose(f); }
static void run(int ms){ for(int i=0;i<ms;i+=2){ T+=2; loop(); } }
static void tap(int sw){ pressed|=1u<<(sw-1); run(100); pressed&=~(1u<<(sw-1)); run(100); }
static void left(){ b1=true; run(100); b1=false; run(100); }
static void holdLeft(){ b1=true; run(800); b1=false; run(100); }
static void both(){ b1=true; b2=true; run(200); b1=false; b2=false; run(100); }
static void right(){ b2=true; run(100); b2=false; run(100); }
static void tick(int n=1){ for(int i=0;i<n;i++){ T+=33; displayTick(); } }
static std::string last24(HardwareSerial&s){ return s.out.size()>=24? s.out.substr(s.out.size()-24):""; }

static void ledsShot(const char*name, int nsamp, int stages[][2]){
  // draws the 24 switch LEDs (physical layout) + 2 buttons for a list of (stage,prog) samples
  const int CW=130, CH=96; int cols=4, rows=(nsamp+cols-1)/cols;
  FILE*f=fopen(name,"wb"); fprintf(f,"P6\n%d %d\n255\n",cols*CW,rows*CH);
  std::vector<uint8_t> img(cols*CW*rows*CH*3,12);
  for(int k=0;k<nsamp;k++){
    ui.bootStage=stages[k][0]; ui.bootProg=stages[k][1]; T+=20; renderLeds();
    int ox=(k%cols)*CW, oy=(k/cols)*CH;
    auto dot=[&](int cx,int cy,uint32_t c,int rad){ int r=(c>>16)&255,g=(c>>8)&255,b=c&255; r=r*2>255?255:r*2; g=g*2>255?255:g*2; b=b*2>255?255:b*2;
      for(int y=-rad;y<=rad;y++)for(int x=-rad;x<=rad;x++) if(x*x+y*y<=rad*rad){ int X=ox+cx+x,Y=oy+cy+y; size_t i=((size_t)Y*cols*CW+X)*3; img[i]=r;img[i+1]=g;img[i+2]=b; } };
    for(int r=0;r<4;r++)for(int c=0;c<6;c++){ int n=LAYOUT[r][c]-1; uint32_t col = n<12? stripRight.px[n] : stripLeft.px[n-12]; dot(14+c*20+(c>=3?8:0), 12+r*18, col, 6); }
    dot(14+2*20+10, 12+4*18+4, stripBtn.px[1], 6); dot(14+3*20+18, 12+4*18+4, stripBtn.px[0], 6);
  }
  fwrite(img.data(),1,img.size(),f); fclose(f);
}
int main(){ setvbuf(stdout,0,_IONBF,0);
  setup();
  CHECK(g_task!=nullptr);
  CHECK(g_ledTask==nullptr && g_semTaken==0);                     // normal operation: no LED keep-alive task (only WiFi mode starts it)
  CHECK(ui.bootStage==1 && !fwQuickBoot);
  // boot input is ignored until the boot is over
  Serial2.out.clear(); tap(3); CHECK(Serial2.out.empty());
  // a button press during boot asks to skip
  b1=true; run(100); b1=false; run(100); CHECK(ui.skipBoot);
  gfx->begin(); gfx->fillScreen(BLACK); bakeUfo(ufoBig,1.1f); bakeUfo(ufoSmall,0.4f);
  autoAdv=true; playBoot(); autoAdv=false;                // skip flag set -> returns immediately
  CHECK(ui.bootStage==0 && !ui.skipBoot);
  ui.bootStage=1; ui.bootProg=0; ui.skipBoot=false;
  autoAdv=true; playBoot(); autoAdv=false; shot("s_boot.ppm");   // full boot
  CHECK(ui.bootStage==0);
  lastMs=millis(); lastPress=ui.pressCount;
  tick(); tick();
  // ---- menu skips greyed rows in 1-to-1 mode
  uiGo(UI_MENU,0); CHECK(ui.cursor==2); run(100); left(); CHECK(ui.cursor==3); left(); CHECK(ui.cursor==4); left(); CHECK(ui.cursor==5); left(); CHECK(ui.cursor==2);
  uiGo(UI_RUN,0); run(100);
  // ---- hold left = back
  { Config sv=cfg; cfg.mode=MODE_CUSTOM;
  uiGo(UI_MENU,0); run(100); left(); CHECK(ui.mode==UI_MENU && ui.cursor==1);   // tap still moves
  holdLeft(); CHECK(ui.mode==UI_RUN);
  uiGo(UI_SETTINGS,2); run(100); holdLeft(); CHECK(ui.mode==UI_MENU && ui.cursor==4);
  uiGo(UI_GROUPS,2); run(100); holdLeft(); CHECK(ui.mode==UI_MENU && ui.cursor==3);
  uiGo(UI_MENU,0); run(100); left(); left(); CHECK(ui.cursor==2);
  uiGo(UI_RUN,0); run(100); cfg=sv; }
  // ---- 1 to 1 mode (default)
  CHECK(cfg.mode==MODE_ONE_TO_ONE);
  Serial2.out.clear(); tap(3); CHECK(Serial2.out=="001000000000000000000000"); tick(3); shot("s_run.ppm");
  tap(3);
  // run screen buttons: both dim white, either opens the menu
  CHECK(ui.col[0]==BC_WHITE && ui.col[1]==BC_WHITE);
  both(); CHECK(ui.mode==UI_MENU); tick(); shot("s_menu_fixed.ppm");
  CHECK(ui.en[1] && !menuRowOn(0) && !menuRowOn(1));   // assign rows unavailable in 1 to 1 mode
  CHECK(ui.cursor==2);                                // opens on the first usable row
  left(); left(); left(); CHECK(ui.cursor==5); right(); CHECK(ui.mode==UI_RUN);
  left(); CHECK(ui.mode==UI_RUN && ui.page==N_PAGES-1); right(); CHECK(ui.page==PAGE_ANIM);   // left/right scroll the pages
  both(); CHECK(ui.mode==UI_MENU);
  left(); left(); CHECK(ui.cursor==4); right(); CHECK(ui.mode==UI_SETTINGS); tick(); shot("s_settings0.ppm");
  // ---- settings
  right(); CHECK(cfg.mode==MODE_CUSTOM); tick(); shot("s_settings_custom.ppm");
  left(); right(); CHECK(cfg.brightness==100); right(); CHECK(cfg.brightness==160); right(); CHECK(cfg.brightness==255); right(); CHECK(cfg.brightness==10); right(); CHECK(cfg.brightness==25);
  left(); right(); CHECK(cfg.onColor==PAL_BLUE+1); for(int i=0;i<9;i++) right(); CHECK(cfg.onColor==PAL_BLUE); tick(); shot("s_settings_color.ppm");
  left(); right(); right(); CHECK(cfg.idleColor==PAL_BLUE+2); cfg.idleColor=PAL_BLUE;
  left(); CHECK(ui.cursor==4); tick(); shot("s_settings_ledcol.ppm"); right(); CHECK(colMode==1); tick(); shot("s_settings_ledcol1.ppm"); right(); CHECK(colMode==0);
  left(); right(); CHECK(cfg.idleGlow==1); tick(); shot("s_settings_idle.ppm"); right(); CHECK(cfg.idleGlow==2); right(); right(); CHECK(cfg.idleGlow==0);
  left(); right(); CHECK(cfg.midiCh==2);
  cfg.brightness=60; cfg.midiCh=1; saveConfig();
  left(); CHECK(ui.cursor==7); cfg.theme=THEME_UFO; right(); CHECK(cfg.theme==THEME_TUBE); tick(); shot("s_settings_tube.ppm"); right(); CHECK(cfg.theme==THEME_AURORA); tick(); shot("s_settings_aurora.ppm"); right(); CHECK(cfg.theme==THEME_DEFAULT); tick(); shot("s_settings_theme.ppm"); right(); CHECK(cfg.theme==THEME_UFO);
  left(); CHECK(ui.cursor==8); tick(); shot("s_settings_scrolled.ppm"); left(); CHECK(ui.cursor==9); tick(); shot("s_settings_check.ppm"); left(); CHECK(ui.cursor==10); tick(); shot("s_settings_reset.ppm"); left(); CHECK(ui.cursor==11); tick(); right(); CHECK(ui.mode==UI_MENU && ui.cursor==4);
  left(); right(); CHECK(ui.mode==UI_RUN);
  // ---- custom mode is blank
  Serial2.out.clear(); tap(3); CHECK(Serial2.out.empty()); CHECK(chOf(2)==UNASSIGNED);
  // ---- assign flow (custom)
  strcpy(chName[11],"BIG MUFF"); strcpy(chName[2],"COMPRESSOR"); strcpy(chName[3],"DELAY"); strcpy(chName[5],"WAH");
  both(); CHECK(ui.cursor==0 && ui.en[1]); right(); CHECK(ui.mode==UI_ASSIGN && ui.step==0); tick(); shot("s_assign0.ppm");
  tap(7); CHECK(ui.step==1 && ui.selSw==6); tick(); shot("s_assign1a.ppm");
  CHECK(!ui.en[1]); right(); CHECK(ui.step==1);
  tap(12); CHECK(ui.selCh==11 && ui.en[1]); tick(); shot("s_assign1b.ppm");
  right(); CHECK(cfg.swToCh[6]==11 && ui.toast==1); tick(); shot("s_assign_saved.ppm");
  run(1500); CHECK(ui.toast==0);
  tap(2); tap(12); tick(); shot("s_assign_dup.ppm"); left(); CHECK(cfg.swToCh[1]==UNASSIGNED);
  left(); CHECK(ui.mode==UI_MENU && ui.cursor==0);
  // unassign
  left(); right(); CHECK(ui.mode==UI_ASSIGN && ui.unassign); tap(7); tick(); shot("s_unassign.ppm"); right(); CHECK(cfg.swToCh[6]==UNASSIGNED);
  left(); CHECK(ui.mode==UI_MENU);
  cfg.swToCh[6]=11; cfg.swToCh[2]=2; cfg.swToCh[3]=3; cfg.swToCh[7]=7; saveConfig();
  // ---- groups
  CHECK(ui.cursor==1); left(); left(); CHECK(ui.cursor==3); right(); CHECK(ui.mode==UI_GROUPS); tick(); shot("s_groups.ppm");
  right(); CHECK(ui.mode==UI_GROUP_EDIT);
  tap(3); tap(4); tap(8); tick(); shot("s_groupedit.ppm");
  CHECK(ui.mask==((1u<<2)|(1u<<3)|(1u<<7)));
  right(); CHECK(ui.mode==UI_GROUPS && cfg.groups[0]==((1u<<2)|(1u<<3)|(1u<<7)));
  strcpy(grpName[0],"DRIVES"); uiBump(); tick(); shot("s_groups_named.ppm"); grpName[0][0]=0; uiBump(); tick();   // a named group shows its name
  for(int i=0;i<6;i++) left(); CHECK(ui.cursor==6); right(); CHECK(ui.mode==UI_MENU);
  for(int i=0;i<2;i++) left(); right(); CHECK(ui.mode==UI_RUN);
  // run: exclusion + idle glow LED values
  allOff(); Serial2.out.clear(); tap(3); tap(4); CHECK(last24(Serial2)=="000100000000000000000000");
  cfg.idleGlow=1; frameValid=false; run(20);
  CHECK(stripRight.px[2]==Adafruit_NeoPixel::Color(0,1,8));                 // switch 3: assigned, off -> LOW idle glow, not zero
  CHECK(stripRight.px[3]==Adafruit_NeoPixel::Color(0,14,60));               // switch 4 on at brightness 60
  CHECK(stripRight.px[0]==0);                                               // switch 1 unassigned -> dark
  cfg.idleColor=0; frameValid=false; run(20); CHECK(stripRight.px[2]==Adafruit_NeoPixel::Color(8,0,0));   // red idle
  cfg.idleColor=PAL_BLUE; cfg.idleGlow=0;
  // LED output: each strip set up once and kept; only the strip that changed is sent; bits timed like the library
  run(20); CHECK(g_rmtInit==3);
  { int wR=g_rmtWrites[PIN_LED_RIGHT], wL=g_rmtWrites[PIN_LED_LEFT], wB=g_rmtWrites[PIN_LED_BTN];
    tap(3); run(5);
    CHECK(g_rmtWrites[PIN_LED_RIGHT]>wR && g_rmtWrites[PIN_LED_LEFT]==wL && g_rmtWrites[PIN_LED_BTN]==wB && g_rmtInit==3);
    CHECK(g_rmtLastBits==12*24);
    uint8_t first=stripRight.raw[0]; bool one=(first>>7)&1;
    CHECK(g_rmtFirst.level0==1 && g_rmtFirst.level1==0 && g_rmtFirst.duration0==(one?8u:4u) && g_rmtFirst.duration1==(one?4u:8u));
    tap(3); run(5); }
  // MIDI ignored in a menu, works in run
  { uint32_t pc0=ui.pressCount, ns=ui.nameSeq; Serial1.feedb({0xC0,0,0xC0,10,0xC0,100}); run(10); CHECK(Str[9]=='1');
    CHECK(ui.pressCount==pc0+1 && ui.nameSeq==ns+1 && ui.nameCh==100);                    // MIDI jumps the animation like a footswitch
    CHECK(ui.runOn==MASK(9) && !ui.staged);
    // a burst without PC 100: the screen keeps the old state until MIDI_SETTLE_MS of quiet, then jumps once,
    // and the rack gets the final state once at that moment (no PC 100 needed)
    size_t o0=Serial2.out.size();
    Serial1.feedb({0xC0,40}); run(10); CHECK(Str[9]=='0' && ui.pressCount==pc0+1 && ui.runOn==MASK(9) && !ui.staged && Serial2.out.size()==o0);
    run(200); CHECK(ui.pressCount==pc0+2 && ui.nameSeq==ns+2 && ui.runOn==0 && !ui.staged);
    CHECK(Serial2.out.size()==o0+24 && last24(Serial2)=="000000000000000000000000");
    o0=Serial2.out.size();
    Serial1.feedb({0xC0,10}); run(10); Serial1.feedb({0xC0,3}); run(10); Serial1.feedb({0xC0,0}); run(10); Serial1.feedb({0xC0,12}); run(10);
    CHECK(ui.pressCount==pc0+2 && ui.runOn==0 && Serial2.out.size()==o0);                  // in the middle: nothing shown or sent yet
    { uint32_t f0=g_rmtWrites[PIN_LED_RIGHT]; run(100); CHECK(g_rmtWrites[PIN_LED_RIGHT]==f0 && Serial2.out.size()==o0); }   // LEDs keep the old state too
    run(100); CHECK(ui.pressCount==pc0+3 && ui.nameSeq==ns+3 && ui.runOn==MASK(11) && Str[9]=='0');   // only the final state, one jump
    CHECK(Serial2.out.size()==o0+24 && last24(Serial2)=="000000000001000000000000" && !ui.staged); // ...and one send to the rack
    // gaps inside a preset like the owner's MC6 (up to ~70 ms) do not split it
    o0=Serial2.out.size();
    Serial1.feedb({0xC0,0}); run(70); Serial1.feedb({0xC0,4}); run(70); Serial1.feedb({0xC0,24}); run(70);
    CHECK(Serial2.out.size()==o0);
    run(150); CHECK(Serial2.out.size()==o0+24 && last24(Serial2)=="000100000000000000000001");
    run(500); CHECK(Serial2.out.size()==o0+24);                                              // and nothing more later
    Serial1.feedb({0xC0,0,0xC0,12,0xC0,100}); run(10);                                      // back to channel 12 for the checks below
    // a burst ending with PC 100: shown and sent at once, and only once
    o0=Serial2.out.size();
    Serial1.feedb({0xC0,0}); run(10); Serial1.feedb({0xC0,2}); run(10); Serial1.feedb({0xC0,5}); run(10);
    CHECK(ui.runOn==MASK(11) && ui.pressCount==pc0+5 && Serial2.out.size()==o0);
    Serial1.feedb({0xC0,100}); run(4); CHECK(ui.runOn==(MASK(1)|MASK(4)) && !ui.staged && ui.pressCount==pc0+6 && last24(Serial2)=="010010000000000000000000");
    run(300); CHECK(Serial2.out.size()==o0+24);                                              // PC 100 sent it; no second send
    // a footswitch press ends an open burst straight away and its own toast wins
    Serial1.feedb({0xC0,0}); run(10); CHECK(ui.runOn==(MASK(1)|MASK(4)));
    CHECK(chOf(7)==7);                                                                      // footswitch 8 = channel 8 here
    { size_t o1=Serial2.out.size();
    pressed|=1u<<7; run(100); CHECK(ui.runOn==MASK(7) && ui.nameCh==7 && ui.nameOn && ui.pressCount==pc0+8); pressed&=~(1u<<7); run(100);
    run(300); CHECK(ui.pressCount==pc0+8);                                                  // and nothing jumps again later
    CHECK(Serial2.out.size()==o1+24); }                                                     // the press sent it; the burst is not sent again
    Serial1.feedb({0xC0,0,0xC0,10,0xC0,100}); run(10); }
  CHECK(Str[9]=='1');
  both(); Serial1.feedb({0xC0,0,0xC0,100}); run(10); CHECK(Str[9]=='1'); CHECK(strstr(midiLog.line[0],"IGNORED")!=nullptr);
  left(); left(); left(); left(); left(); right(); CHECK(ui.mode==UI_RUN);
  Config saved=cfg; memset(&cfg,0,sizeof cfg); loadConfig(); CHECK(memcmp(&saved,&cfg,sizeof cfg)==0);
  // ---- both buttons together leave the menu immediately
  both(); CHECK(ui.mode==UI_MENU);
  b1=true; b2=true; run(200); CHECK(ui.mode==UI_RUN); b1=false; b2=false; run(100);
  both(); CHECK(ui.mode==UI_MENU); left(); left(); left(); left(); right(); CHECK(ui.mode==UI_SETTINGS); left(); left();
  b1=true; run(20); b2=true; run(200); CHECK(ui.mode==UI_RUN); b1=false; b2=false; run(100);   // second button 20 ms later still counts
  CHECK(cfg.midiCh==1);                                               // nothing was changed by the first press
  // group editor: unsaved changes are dropped on exit
  { uint32_t before=cfg.groups[1]; both(); left(); left(); left(); CHECK(ui.cursor==3); right(); CHECK(ui.mode==UI_GROUPS); left(); right(); CHECK(ui.mode==UI_GROUP_EDIT); tap(3);
    b1=true; b2=true; run(200); b1=false; b2=false; run(100); CHECK(ui.mode==UI_RUN && cfg.groups[1]==before); }
  // in RUN, both together open the menu; a single button only scrolls
  both(); CHECK(ui.mode==UI_MENU); both(); CHECK(ui.mode==UI_RUN);
  right(); CHECK(ui.mode==UI_RUN && ui.page==PAGE_CHAIN); left(); CHECK(ui.page==PAGE_ANIM);
  // ---- per-channel colours
  cfg.mode=MODE_ONE_TO_ONE; cfg.brightness=60; cfg.idleGlow=0; allOff(); colMode=0; memset(chCol,255,sizeof(chCol)); frameValid=false; saveColors();
  tap(3); run(20); CHECK(stripRight.px[2]==palCol(cfg.onColor,60));                                 // uniform: ON colour
  chCol[2]=0; frameValid=false; run(20); CHECK(stripRight.px[2]==palCol(cfg.onColor,60));           // colours ignored while uniform
  colMode=1; frameValid=false; run(20); CHECK(stripRight.px[2]==palCol(0,60));                      // per channel: red
  chCol[2]=255; frameValid=false; run(20); CHECK(stripRight.px[2]==palCol(cfg.onColor,60));         // default follows the ON colour
  tap(3); allOff(); colMode=0; saveColors();
  both(); right(); CHECK(ui.mode==UI_COLOR && ui.step==0); tick(); shot("c_color0.ppm");   // menu row CHANNEL COLORS (works in 1 to 1)
  tap(5); CHECK(ui.step==1 && ui.selCh==4 && ui.pend==255); tick(); shot("c_color1.ppm");
  left(); CHECK(ui.pend==0); left(); left(); CHECK(ui.pend==2); tick(); shot("c_color2.ppm");
  run(20); CHECK(stripRight.px[4]==palCol(2,60));                                                   // its LED previews the colour
  right(); CHECK(ui.step==0 && chCol[4]==2 && colMode==1 && ui.toast==1); tick(); shot("c_color_saved.ppm");
  tap(5); for(int i=0;i<9;i++) left(); CHECK(ui.pend==9 || ui.pend==255 || ui.pend<10); { uint8_t cp=ui.pend; left(); CHECK(cp==9 ? ui.pend==255 : true); }
  right(); { uint8_t m=colMode; uint8_t c4=chCol[4]; colMode=7; memset(chCol,9,sizeof(chCol)); loadColors(); CHECK(colMode==m && chCol[4]==c4); }   // persisted
  tap(5); chCol[4]=2; left(); left(); CHECK(ui.pend!=2); left(); left(); left(); left(); left(); left(); left(); left(); left(); left(); left(); CHECK(ui.pend<=255);
  b1=true; b2=true; run(200); b1=false; b2=false; run(100); CHECK(ui.mode==UI_RUN);
  // assign flow in per-channel mode ends in the colour step
  cfg.mode=MODE_CUSTOM; colMode=1; chCol[11]=255; ui.unassign=false; uiGo(UI_ASSIGN,0); tap(7); tap(12); right();
  CHECK(ui.mode==UI_COLOR && ui.step==1 && ui.selCh==11 && ui.selSw==6 && cfg.swToCh[6]==11); left(); right(); CHECK(chCol[11]==0 && ui.step==0);
  ui.unassign=false; uiGo(UI_ASSIGN,0); colMode=0; tap(7); tap(12); right(); CHECK(ui.mode==UI_ASSIGN && ui.step==0);  // uniform: no colour step
  uiGo(UI_RUN,0); cfg.mode=MODE_ONE_TO_ONE; saveConfig();
  // ---- boot LED samples (written as a picture)
  cfg.mode=MODE_ONE_TO_ONE; cfg.brightness=60;
  int st[][2]={{1,70},{1,140},{1,230},{2,60},{2,160},{2,250},{3,10},{3,70},{3,130},{3,190},{3,250},{3,255},{4,0},{4,60},{4,130},{4,250},{5,10},{5,60},{5,110},{5,160},{5,210},{5,250},{6,0},{6,128}};
  ledsShot("leds_boot.ppm",24,st);
  ui.bootStage=0;
  // ---- pages
  { const char *nm[24]={"TS808","BIG MUFF","COMPRESSOR","DELAY","REVERB","WAH","CHORUS","FUZZ FACE","OCTAVER","PHASER","BOOST","TREMOLO","FLANGER","RAT","KLON","LOOPER","TUNER","VOLUME","DRIVE","WWWWWWWWWWWW","","","","LAST ONE"};
    for(int c=0;c<24;c++) strcpy(chName[c],nm[c]); }
  cfg.theme=THEME_DEFAULT; cfg.mode=MODE_ONE_TO_ONE; cfg.onColor=PAL_BLUE; allOff(); frameValid=false; uiGo(UI_RUN,0); ui.page=PAGE_ANIM; run(60); tick(3); shot("p_wave0.ppm");
  tap(3); tick(1); T+=100; tick(1); tap(24); run(100); tick(6); shot("p_wave1.ppm");
  // pedal-name toast on the wave page (switch 3 = channel 3 = COMPRESSOR, now ON) and on the UFO page
  allOff(); run(20); { uint32_t s0=ui.nameSeq; tap(3); CHECK(ui.nameSeq==s0+1 && ui.nameCh==2 && ui.nameOn); } tick(2); T+=100; tick(2); CHECK(toastLive && toastBandOn); shot("p_toast_wave.ppm");
  T+=2000; tick(2); CHECK(!toastLive && !toastBandOn); shot("p_toast_wave_gone.ppm");
  tap(3); CHECK(!ui.nameOn); tick(2); T+=100; tick(2); shot("p_toast_wave_off.ppm");
  cfg.theme=THEME_UFO; shownMode=255; tick(3); tap(19); tick(2); T+=100; tick(2); CHECK(toastLive); shot("p_toast_ufo.ppm"); T+=2000; tick(2); CHECK(!toastLive); cfg.theme=THEME_DEFAULT; shownMode=255;
  tick(3); Serial1.feedb({0xC0,3,0xC0,4}); run(200); tick(2); T+=100; tick(2); CHECK(toastLive && toastPlain && !strcmp(toastName,"MIDI")); shot("p_toast_midi.ppm"); T+=2000; tick(2); CHECK(!toastLive);
  { uint32_t s0=ui.nameSeq; strcpy(chName[4],""); tap(5); T+=100; tick(2); CHECK(ui.nameSeq==s0+1 && !toastLive); strcpy(chName[4],"REVERB"); }   // unnamed channel: no toast
  allOff(); run(20); ui.page=PAGE_ANIM; shownMode=255; tick(2);
  cfg.theme=THEME_UFO; ui.page=PAGE_ANIM; shownMode=255; tick(3); shot("p_ufo.ppm"); cfg.theme=THEME_DEFAULT; shownMode=255;
  allOff(); run(20); tap(3); tap(10); tap(24); run(60); CHECK(ui.runOn==((1u<<2)|(1u<<9)|(1u<<23)));
  right(); CHECK(ui.page==PAGE_CHAIN); run(60); tick(2); shot("p_rack.ppm");
  cfg.groups[0]=(1u<<2)|(1u<<3)|(1u<<9); cfg.groups[3]=(1u<<9)|(1u<<10); uiBump(); tick(2); shot("p_rack_groups.ppm");
  shot("p_chain3.ppm");
  { uint32_t save=ui.runOn; const int sets[][12]={{0},{1,3,9,13,19,23},{0,1,2,3,4,5,6,7,8,9,10,11},{-1}};
    ui.runOn=0; uiBump(); tick(2); shot("p_chain0.ppm");
    ui.runOn=0; for(int c: {0,2,7,9,13,19,23}) ui.runOn|=1u<<c; uiBump(); tick(2); shot("p_chain7.ppm");
    ui.runOn=0; for(int c=0;c<10;c++) ui.runOn|=1u<<(c*2); uiBump(); tick(2); shot("p_chain10.ppm");
    ui.runOn=0; for(int c=0;c<11;c++) ui.runOn|=1u<<(c*2); uiBump(); tick(2); shot("p_chain11.ppm");
    ui.runOn=0xFFFFFF; uiBump(); tick(2); shot("p_chain24.ppm");
    for(int cnt: {1,2,4,5,6,9}){ ui.runOn=0; for(int c=0;c<cnt;c++) ui.runOn|=1u<<(c*3%24); uiBump(); tick(2); char fn[32]; snprintf(fn,32,"p_chainN%d.ppm",cnt); shot(fn); }
    (void)sets; ui.runOn=save; uiBump(); tick(2); }
  right(); CHECK(ui.page==PAGE_PEDALS); tick(2); shot("p_pedals.ppm");
  for(int c=0;c<24;c++) chName[c][0]=0; uiBump(); tick(2); shot("p_pedals_empty.ppm");
  { const char *nm[24]={"TS808","BIG MUFF","COMPRESSOR","DELAY","REVERB","WAH","CHORUS","FUZZ FACE","OCTAVER","PHASER","BOOST","TREMOLO","FLANGER","RAT","KLON","LOOPER","TUNER","VOLUME","DRIVE","WWWWWWWWWWWW","","","","LAST ONE"}; for(int c=0;c<24;c++) strcpy(chName[c],nm[c]); }
  uiBump(); tick(2);
  left(); CHECK(ui.page==PAGE_CHAIN); tick(2); shot("p_chain_names.ppm");
  { // CHAIN page: an exclusion group is one tile, the tuner is left out; tuner on = chain on hold + the LEDs of what is on pulse
    uint32_t sg[NUM_GROUPS]; memcpy(sg,cfg.groups,sizeof(sg)); uint32_t so=ui.runOn; char sv[NUM_CH]; memcpy(sv,viewStr,NUM_CH); char ss[NUM_CH]; memcpy(ss,Str,NUM_CH);
    memset(cfg.groups,0,sizeof(cfg.groups)); cfg.groups[3]=(1u<<15)|(1u<<16)|(1u<<17)|(1u<<18); strcpy(grpName[3],"MOD"); tunerCh=17;   // channel 17 = "TUNER"
    static ChainSlot s[NUM_CH]; ui.runOn=0; int n=chainSlots(s);
    CHECK(n==18 && s[15].grp==3 && !s[15].on && !strcmp(s[15].name,"MOD") && !strcmp(s[16].name,"WWWWWWWWWWWW") && !strcmp(s[17].name,"LAST ONE"));
    ui.runOn=1u<<17; n=chainSlots(s); CHECK(n==18 && s[15].on && !strcmp(s[15].name,"VOLUME"));
    { uint32_t g3=cfg.groups[3]; cfg.groups[3]=0; cfg.groups[1]=(1u<<0)|(1u<<8)|(1u<<9)|(1u<<10); ui.runOn=0;   // like the owner's group 2 (1 9 10 11):
      n=chainSlots(s); CHECK(!strcmp(s[0].name,"BIG MUFF") && s[7].grp==1 && s[6].grp<0);                   // all off: the tile sits at 9, where most of it is
      ui.runOn=1u<<0; n=chainSlots(s); CHECK(s[0].grp==1 && s[0].on && !strcmp(s[0].name,"TS808") && !strcmp(s[1].name,"BIG MUFF"));   // channel 1 on: at 1
      ui.runOn=1u<<10; n=chainSlots(s); CHECK(s[7].grp==1 && !strcmp(s[7].name,"BOOST") && !strcmp(s[6].name,"FUZZ FACE")); // channel 11 on: at 11, after 8
      cfg.groups[1]=0; cfg.groups[3]=g3; }
    grpName[3][0]=0; ui.runOn=0; n=chainSlots(s); CHECK(!strcmp(s[15].name,"GROUP 4"));
    ui.runOn=1u<<21; n=chainSlots(s); CHECK(n==19 && !strcmp(s[17].name,"CH 22") && s[17].on);                // unnamed: only while on
    strcpy(grpName[3],"MOD"); ui.runOn=(1u<<0)|(1u<<4)|(1u<<17)|(1u<<23); uiBump(); tick(2); shot("p_chain_groups.ppm");
    viewStr[16]='1'; ui.runOn|=1u<<16; CHECK(tunerOn()); uiBump(); tick(2); shot("p_chain_tuner.ppm");
    viewStr[16]=sv[16]; memset(cfg.groups,0,sizeof(cfg.groups)); tunerCh=0; ui.runOn=0x00F0F0; uiBump(); tick(2); shot("p_chain_all.ppm");
    { char keep[24][NAME_LEN+1]; memcpy(keep,chName,sizeof(keep));
      for(int cnt: {1,4,5,8,12}){ memset(chName,0,sizeof(chName)); for(int c=0;c<cnt;c++) strcpy(chName[c],keep[c]); ui.runOn=0x5; uiBump(); tick(2); char fn[32]; snprintf(fn,32,"p_chainS%d.ppm",cnt); shot(fn); }
      memcpy(chName,keep,sizeof(keep)); }
    // LEDs: with the tuner on, a pedal that is on pulses; the tuner's own LED stays steady; tuner off = steady again
    memcpy(cfg.groups,sg,sizeof(sg)); tunerCh=17; allOff(); Str[0]='1'; run(20);
    int w0=-1,w16=-1; for(int i=0;i<NUM_SW;i++){ if(chOf(i)==0) w0=i; if(chOf(i)==16) w16=i; }
    CHECK(w0>=0 && w16>=0);
    uint32_t full0 = w0>=0 ? lastFrame[w0] : 0;
    T+=537; Str[16]='1'; run(1); CHECK(tunerOn()); CHECK(w0<0 || lastFrame[w0]==full0);      // the pulse starts at full brightness: no jump
    run(20);
    if(w0>=0 && w16>=0){ uint32_t a0=lastFrame[w0],mn=a0,mx=a0,t16=lastFrame[w16]; bool steady=true;
      for(int k=0;k<8;k++){ run(200); uint32_t v=lastFrame[w0]; if(v<mn)mn=v; if(v>mx)mx=v; if(lastFrame[w16]!=t16) steady=false; }
      CHECK(mn!=mx && steady);
      Str[16]='0'; run(20); CHECK(!tunerOn()); a0=lastFrame[w0]; bool same=true; for(int k=0;k<4;k++){ run(200); if(lastFrame[w0]!=a0) same=false; } CHECK(same); }
    tunerCh=0; grpName[3][0]=0; memcpy(cfg.groups,sg,sizeof(sg)); memcpy(Str,ss,NUM_CH); run(20); CHECK(ui.runOn==so); (void)sv; tick(2); }
  right(); CHECK(ui.page==PAGE_PEDALS);
  right(); CHECK(ui.page==PAGE_MIDI); tick(2); shot("p_midi0.ppm");
  uint32_t cnt0=midiLog.count; Serial1.feedb({0xC0,5,0xC0,33,0xC0,100}); run(20); Serial1.feedb({0xC1,7}); run(20); Serial1.feedb({0xC0,100}); run(20); Serial1.feedb({0xC0,9}); run(200); tick(2); shot("p_midi1.ppm");
  CHECK(!ui.staged && last24(Serial2)==std::string(Str,NUM_CH)); CHECK(midiLog.count==cnt0+5);   // PC 9 without PC 100: sent after the quiet time
  right(); CHECK(ui.page==PAGE_SYS); tick(2); shot("p_sys.ppm");
  right(); CHECK(ui.page==PAGE_ANIM);
  // page is remembered: written to flash ~1.5 s after the last scroll
  right(); right(); right(); run(1700); { Config sv=cfg; cfg.page=0; loadConfig(); CHECK(cfg.page==PAGE_MIDI); (void)sv; }
  ui.page=PAGE_ANIM; cfg.page=0;
  cfg.onColor=3; ui.page=PAGE_ANIM; shownMode=255; tick(2); T+=100; tick(2); cfg.onColor=PAL_BLUE;
  cfg.onColor=1; uiGo(UI_SETTINGS,2); run(60); tick(2); shot("n_set_orange.ppm"); uiGo(UI_MENU,2); run(60); tick(2); shot("n_menu_orange.ppm"); cfg.onColor=PAL_BLUE;
  cfg.theme=THEME_UFO; uiGo(UI_MENU,2); run(60); tick(2); shot("u_menu.ppm"); cfg.theme=THEME_DEFAULT; uiGo(UI_RUN,0); run(60);
  // intro
  cfg.onColor=1;
  gfx->fillScreen(BLACK); introLine(376,1); introLogo(200,1); shot("n_intro_mid.ppm"); introLogo(500,1); introText(1); shot("n_intro_full.ppm"); introLine(376,.4); introLogo(500,.4); introText(.4); shot("n_intro_fade.ppm"); cfg.onColor=PAL_BLUE;
  ui.skipBoot=false; ui.bootStage=1; ui.bootProg=0; gfx->fillScreen(BLACK);
  { autoAdv=true; int seen[8]={0}; (void)seen; playBootDefault(); autoAdv=false; }
  CHECK(ui.bootStage==0); shot("n_boot_end.ppm");
  { int st[][2]={{1,60},{1,200},{2,40},{2,110},{2,180},{3,100},{4,100},{5,60},{5,150},{5,230},{6,0},{6,200}};
    cfg.theme=THEME_DEFAULT; ledsShot("leds_boot_n.ppm",12,st); ui.bootStage=0; }
  cfg.theme=THEME_UFO;
  // ---- UPDATE MODE
  cfg.theme=THEME_UFO; cfg.mode=MODE_ONE_TO_ONE; uiGo(UI_SETTINGS,8); run(60); tick(2); ESP.restarted=false;
  right(); CHECK(ui.mode==UI_UPDATE); run(60); tick(2); CHECK(upUi.state==UP_SETUP && WiFi.apOn && upNetN==3);   // 4 scan results, one duplicate name
  CHECK(g_ledTask!=nullptr && g_semTaken==0);                     // WiFi mode started the LED keep-alive task; every renderLeds() released its lock
  CHECK(!strcmp(upNets[0],"HomeNet") && upNetRssi[0]==-60); shot("up_setup.ppm");
  upServer.req("GET","/"); CHECK(upServer.code==200 && upServer.body.find("id=tabs")!=std::string::npos && upServer.body.find("Save and connect")!=std::string::npos);
  upServer.req("GET","/api/nets"); CHECK(upServer.code==200 && upServer.body.find("\"s\":\"HomeNet\"")!=std::string::npos);
  upServer.req("GET","/api/state"); CHECK(upServer.body.find("\"ap\":1")!=std::string::npos && upServer.body.find("\"ver\":\"1.1.0\"")!=std::string::npos);
  upServer.req("GET","/generate_204"); CHECK(upServer.code==302);                                                        // captive portal redirect
  upServer.args["ssid"]="HomeNet"; upServer.args["pass"]="secret pw"; upServer.req("POST","/save"); CHECK(upServer.code==200 && upServer.body=="OK");
  run(1200); CHECK(upUi.state==UP_JOINING && WiFi.lastSsid=="HomeNet" && WiFi.lastPass=="secret pw" && !WiFi.apOn); tick(2); shot("up_joining.ppm");
  { char b[40]=""; CHECK(prefs.getString("wssid",b,sizeof b)==0); }                                                      // not saved until it works
  WiFi.st=WL_CONNECTED; run(60); CHECK(upUi.state==UP_READY && !strcmp(upUi.ip,"192.168.18.57")); tick(2); shot("up_ready.ppm");
  { char b[40]=""; prefs.getString("wssid",b,sizeof b); CHECK(!strcmp(b,"HomeNet")); }
  upServer.req("GET","/"); CHECK(upServer.body.find("Upload and restart")!=std::string::npos && upServer.body.find("data:image/png;base64,iVBOR")!=std::string::npos && upServer.body.find("</html>")!=std::string::npos);
  { std::ofstream o("page.html"); o<<upServer.body; }
  // ---- the browser may keep the page: tagged with this build, a repeat visit with the same tag gets 304 and no page
  { std::string tag=upServer.sent["ETag"]; CHECK(tag.size()>10 && tag.find("1.1.0")!=std::string::npos && upServer.sent["Cache-Control"]=="no-cache");
    upServer.hdr["If-None-Match"]=tag.c_str(); upServer.req("GET","/"); CHECK(upServer.code==304 && upServer.body.empty() && upServer.sent["ETag"]==tag);
    upServer.hdr["If-None-Match"]="\"1.0.2-old\""; upServer.req("GET","/"); CHECK(upServer.code==200 && upServer.body.find("</html>")!=std::string::npos);
    upServer.hdr.clear(); }
  // ---- web API: names, settings, assignments, groups
  upServer.req("GET","/api/state"); CHECK(upServer.body.find("\"ap\":0")!=std::string::npos && upServer.body.find("\"ssid\":\"HomeNet\"")!=std::string::npos && upServer.body.find("\"saved\":1")!=std::string::npos && upServer.body.find("\"rssi\":-60")!=std::string::npos);
  { std::string b=upServer.body; fprintf(stderr,"STATE %s\n",b.c_str()); }
  upServer.args.clear(); upServer.args["n0"]="tube screamer<script>"; upServer.args["n1"]="  big muff!  "; upServer.args["n2"]=""; upServer.args["n23"]="x\"y\\z";
  upServer.req("POST","/api/names"); CHECK(upServer.body=="OK" && !strcmp(chName[0],"TUBE SCREAME") && !strcmp(chName[1],"BIG MUFF!") && chName[2][0]==0 && !strcmp(chName[23],"XYZ") && !strcmp(chName[3],"DELAY"));
  { char keep[24][NAME_LEN+1]; memcpy(keep,chName,sizeof(keep)); memset(chName,0,sizeof(chName)); loadNames(); CHECK(!memcmp(keep,chName,sizeof(keep))); }
  upServer.args.clear(); upServer.args["mode"]="1"; upServer.args["bright"]="7"; upServer.args["on"]="3"; upServer.args["ic"]="1"; upServer.args["glow"]="2"; upServer.args["midi"]="0"; upServer.args["theme"]="1";
  upServer.req("POST","/api/settings"); CHECK(upServer.body=="OK" && cfg.mode==MODE_CUSTOM && cfg.brightness==255 && cfg.onColor==3 && cfg.idleColor==1 && cfg.idleGlow==2 && cfg.midiCh==0 && cfg.theme==THEME_DEFAULT);
  upServer.args.clear(); upServer.args["bright"]="9"; upServer.args["on"]="12"; upServer.args["glow"]="-1"; upServer.args["midi"]="17"; upServer.args["theme"]="5"; upServer.req("POST","/api/settings");
  CHECK(cfg.brightness==255 && cfg.onColor==3 && cfg.idleGlow==2 && cfg.midiCh==0 && cfg.theme==THEME_DEFAULT);                       // out-of-range values are ignored
  upServer.args.clear(); upServer.args["s0"]="5"; upServer.args["s1"]="0"; upServer.args["s2"]="25"; upServer.req("POST","/api/assign");
  CHECK(cfg.swToCh[0]==4 && cfg.swToCh[1]==UNASSIGNED && cfg.swToCh[2]==UNASSIGNED);
  upServer.args.clear(); upServer.args["g0"]="7"; upServer.args["g1"]="4294967295"; upServer.req("POST","/api/groups"); CHECK(cfg.groups[0]==7 && cfg.groups[1]==0xFFFFFFu);
  { Config sv=cfg; memset(&cfg,0,sizeof(cfg)); loadConfig(); CHECK(cfg.swToCh[0]==4 && cfg.groups[0]==7 && cfg.onColor==3); (void)sv; }   // all of it persisted
  upServer.req("GET","/api/state"); CHECK(upServer.body.find("\"mode\":1")!=std::string::npos && upServer.body.find("\"bright\":7")!=std::string::npos && upServer.body.find("\"sw\":[5,0,0")!=std::string::npos && upServer.body.find("\"gr\":[7,16777215")!=std::string::npos);
  // group names (cleaned like pedal names) and the tuner channel: saved, reloaded, in the state data
  upServer.args.clear(); upServer.args["gn0"]="mod fx!"; upServer.args["gn5"]="a very long group name"; upServer.req("POST","/api/groups");
  CHECK(upServer.body=="OK" && !strcmp(grpName[0],"MOD FX!") && !strcmp(grpName[5],"A VERY LONG") && cfg.groups[0]==7);
  upServer.args.clear(); upServer.args["tuner"]="17"; upServer.req("POST","/api/settings"); CHECK(tunerCh==17);
  upServer.args["tuner"]="25"; upServer.req("POST","/api/settings"); CHECK(tunerCh==17);                // out of range: ignored
  { tunerCh=0; memset(grpName,0,sizeof(grpName)); loadGroupNames(); CHECK(tunerCh==17 && !strcmp(grpName[0],"MOD FX!")); }
  upServer.req("GET","/api/state"); CHECK(upServer.body.find("\"gn\":[\"MOD FX!\",\"\"")!=std::string::npos && upServer.body.find("\"tuner\":17}")!=std::string::npos);
  upServer.args.clear(); upServer.args["tuner"]="0"; upServer.req("POST","/api/settings"); CHECK(tunerCh==0);
  memset(grpName,0,sizeof(grpName)); saveGroupNames();
  cfg.mode=MODE_ONE_TO_ONE; cfg.brightness=60; cfg.onColor=PAL_BLUE; cfg.idleColor=PAL_BLUE; cfg.idleGlow=0; cfg.midiCh=1; cfg.theme=THEME_UFO; memset(cfg.swToCh,UNASSIGNED,sizeof(cfg.swToCh)); memset(cfg.groups,0,sizeof(cfg.groups)); saveConfig();
  // web API
  colMode=0; upServer.args.clear(); upServer.args["cm"]="1"; upServer.args["c3"]="5"; upServer.args["c4"]="-1"; upServer.args["c5"]="99";
  upServer.req("POST","/api/colors"); CHECK(upServer.body=="OK" && colMode==1 && chCol[3]==5 && chCol[4]==255 && chCol[5]==255);
  upServer.req("GET","/api/state"); CHECK(upServer.body.find("\"cm\":1,\"cc\":[")!=std::string::npos && upServer.body.find(",5,-1,-1,")!=std::string::npos);
  colMode=0; memset(chCol,255,sizeof(chCol)); saveColors();
  // firmware upload
  upServer.args.clear(); upServer.args["size"]="7180"; upServer.up.status=UPLOAD_FILE_START; upServer.upl["/update"](); CHECK(upUi.state==UP_UPLOADING && upUi.totalKb==8);
  for(int k=0;k<5;k++){ upServer.up.status=UPLOAD_FILE_WRITE; upServer.up.currentSize=1436; T+=400; upServer.upl["/update"](); }
  tick(2); shot("up_uploading.ppm"); CHECK(upUi.kb==7);
  upUi.state=UP_UPLOADING; upUi.kb=1; upUi.totalKb=0; uiBump(); tick(2); shot("up_uploading_nototal.ppm"); upUi.kb=7; upUi.totalKb=8; uiBump(); tick(2);
  upServer.up.status=UPLOAD_FILE_END; upServer.upl["/update"](); upServer.post["/update"](); CHECK(upServer.body=="OK" && upUi.state==UP_DONE); tick(2); shot("up_done.ppm");
  ESP.restarted=false; run(1800); CHECK(ESP.restarted);
  // failed upload leaves update mode running
  upUi.state=UP_READY; upRestartAt=0; ESP.restarted=false; Update.failBegin=true; upServer.up.status=UPLOAD_FILE_START; upServer.upl["/update"](); upServer.post["/update"]();
  CHECK(upServer.body.find("FAILED")==0 && upUi.state==UP_READY); Update.failBegin=false; CHECK(!ESP.restarted);
  // hold left = forget network -> back to phone setup
  b1=true; run(1200); b1=false; run(60); CHECK(upUi.state==UP_SETUP && WiFi.apOn); { char b[40]=""; CHECK(prefs.getString("wssid",b,sizeof b)==0); }
  // wrong password: join times out, back to setup with a message
  upServer.args["ssid"]="HomeNet"; upServer.args["pass"]="badpassword"; upServer.req("POST","/save"); WiFi.st=WL_DISCONNECTED; run(1200); CHECK(upUi.state==UP_JOINING);
  upWifiEvent(5, WiFiEventInfo_t{{15}}); run(300); CHECK(!strcmp(upUi.msg,"WRONG PASSWORD?")); tick(2); shot("up_joining_err.ppm");
  run(21000); CHECK(upUi.state==UP_SETUP && !strcmp(upUi.msg,"COULDN'T JOIN - WRONG PASSWORD?"));
  upReason=0; upServer.args["pass"]="short"; upServer.req("POST","/save"); CHECK(upServer.code==400);
  upServer.args["pass"]="longenough"; upServer.req("POST","/save"); run(1300); WiFi.st=WL_NO_SSID_AVAIL; run(21000); CHECK(!strcmp(upUi.msg,"COULDN'T JOIN - NETWORK NOT FOUND")); WiFi.st=WL_DISCONNECTED; tick(2); shot("up_fail.ppm"); { char b[40]=""; CHECK(prefs.getString("wssid",b,sizeof b)==0); }
  // re-enter: saved network joins directly
  prefs.putString("wssid","HomeNet"); prefs.putString("wpass","x"); updateBegin(); CHECK(upUi.state==UP_JOINING);
  // both buttons restart
  ESP.restarted=false; both(); CHECK(ESP.restarted);
  uiGo(UI_RUN,0);

  // ---- TUBE AMP / AURORA themes: boot frames, run screens, menus, LED boot
  {
    extern void (*g_delayHook)();
    struct Cap { int stage; int prog; const char*name; };
    static const char* pref; static int shotsLeft; static int lastStageShot; static int nshot;
    auto runBoot=[&](uint8_t th,const char*pf, void(*boot)()){
      cfg.theme=th; ui.bootStage=1; ui.skipBoot=false; pref=pf; nshot=0; lastStageShot=-1;
      g_delayHook=[](){ static int cnt=0; cnt++;
        // capture one frame in the middle of stages 1,2,3,4
        int st=ui.bootStage; if(st>=1&&st<=4&&ui.bootProg>=128&&lastStageShot!=st){ lastStageShot=st; char nm[64]; snprintf(nm,64,"%s_boot%d.ppm",pref,st); shot(nm); nshot++; }
      };
      autoAdv=true; boot(); autoAdv=false; g_delayHook=nullptr;
      CHECK(ui.bootStage==0); CHECK(nshot==4);
    };
    gfx->begin(); gfx->fillScreen(BLACK);
    runBoot(THEME_TUBE,"t_tube",playBootTube);
    runBoot(THEME_AURORA,"t_aur",playBootAurora);
    // LED boot colours stay in range for every stage
    for(int th=2;th<=3;th++){ cfg.theme=th; for(int st=1;st<=6;st++) for(int pr=0;pr<=255;pr+=51){ ui.bootStage=st; ui.bootProg=pr; for(int r=0;r<5;r++)for(int c=0;c<6;c++){ float R,G,B; bootColor(r,c,R,G,B); CHECK(R>=0&&R<=1&&G>=0&&G<=1&&B>=0&&B<=1); } } }
    cfg.theme=THEME_AURORA; cfg.brightness=160; { int st[][2]={{1,60},{1,200},{2,100},{3,40},{3,128},{3,200},{3,250},{4,60}}; ledsShot("leds_aur.ppm",8,st); } cfg.brightness=60;
    ui.bootStage=0;
    // run screens
    cfg.mode=MODE_ONE_TO_ONE; uiGo(UI_RUN,0); ui.page=PAGE_ANIM; allOff(); ui.runOn=(1u<<2)|(1u<<3)|(1u<<9);
    for(int th=2;th<=3;th++){
      cfg.theme=th; shownMode=255; tick(2);
      T+=5000; for(int i=0;i<30;i++){ T+=60; tick(1); }
      shot(th==2?"t_tube_run.ppm":"t_aur_run.ppm");
      ui.pressCount=ui.pressCount+1; ui.nameCh=100; ui.nameSeq=ui.nameSeq+1; ui.pressX=240;
      for(int i=0;i<6;i++){ T+=60; tick(1); }
      shot(th==2?"t_tube_press.ppm":"t_aur_press.ppm"); CHECK(toastLive);
    }
    // menus in each theme
    for(int th=2;th<=3;th++){ cfg.theme=th; uiGo(UI_MENU,2); tick(2); shot(th==2?"t_tube_menu.ppm":"t_aur_menu.ppm"); uiGo(UI_SETTINGS,7); tick(2); shot(th==2?"t_tube_set.ppm":"t_aur_set.ppm"); }
    cfg.theme=THEME_UFO; uiGo(UI_RUN,0); shownMode=255; ui.runOn=0;
    // web: all four themes accepted, 4 out of range ignored
    upServer.args.clear(); upServer.args["theme"]="2"; upServer.req("POST","/api/settings"); CHECK(cfg.theme==THEME_TUBE);
    upServer.args["theme"]="3"; upServer.req("POST","/api/settings"); CHECK(cfg.theme==THEME_AURORA);
    upServer.args["theme"]="4"; upServer.req("POST","/api/settings"); CHECK(cfg.theme==THEME_AURORA);
    cfg.theme=THEME_UFO; saveConfig();
  }

  // ---- factory reset
  {
    cfg.theme=THEME_AURORA; cfg.mode=MODE_CUSTOM; cfg.onColor=2; cfg.midiCh=5; cfg.swToCh[3]=7; cfg.groups[1]=0xFF; strcpy(chName[2],"WAH"); colMode=1; chCol[2]=4; saveConfig(); saveNames(); saveColors();
    Str[3]='1'; uiGo(UI_SETTINGS,10); run(60); tick(2); right(); CHECK(ui.mode==UI_RESET); tick(2); shot("s_reset.ppm");
    left(); CHECK(ui.mode==UI_SETTINGS && ui.cursor==10 && cfg.midiCh==5 && chName[2][0]);                  // cancel: nothing erased
    right(); right(); CHECK(ui.mode==UI_RUN);
    CHECK(cfg.theme==THEME_DEFAULT); CHECK(cfg.mode==MODE_ONE_TO_ONE && cfg.midiCh==1 && cfg.onColor==PAL_BLUE && cfg.groups[1]==0 && cfg.swToCh[3]==UNASSIGNED && !chName[2][0] && colMode==0 && chCol[2]==255 && Str[3]=='0');
    Config sv=cfg; memset(&cfg,0,sizeof cfg); loadConfig(); CHECK(memcmp(&sv,&cfg,sizeof cfg)==0);          // persisted
    loadNames(); CHECK(!chName[2][0]); loadColors(); CHECK(colMode==0 && chCol[2]==255);
    strcpy(chName[2],"COMPRESSOR");
  }

  // ---- GitHub updates (CHECK FOR UPDATES on the unit + the web page)
  {
    #include <openssl/sha.h>
    auto shaHex=[](const std::string&d){ unsigned char o[32]; SHA256((const unsigned char*)d.data(),d.size(),o); char h[65]; for(int i=0;i<32;i++) sprintf(h+2*i,"%02x",o[i]); return std::string(h); };
    auto rel=[](const std::string&ver,size_t size,const std::string&sha){
      return "{\"url\":\"x\",\"tag_name\":\"v"+ver+"\",\"name\":\"ESP_Pedalboard "+ver+"\",\"prerelease\":false,\"assets\":[{\"url\":\"u\",\"id\":1,\"name\":\"ESP_Pedalboard_"+ver+".bin\",\"label\":null,\"uploader\":{\"login\":\"x\"},\"content_type\":\"application/octet-stream\",\"state\":\"uploaded\",\"size\":"+std::to_string(size)+",\"digest\":"+(sha.empty()?std::string("null"):"\"sha256:"+sha+"\"")+",\"download_count\":0,\"browser_download_url\":\"https://github.com/byankello18/ESP32-PedalBoard/releases/download/v"+ver+"/ESP_Pedalboard_"+ver+".bin\"}]}"; };
    std::string data(200000,0); for(size_t i=0;i<data.size();i++) data[i]=(char)(i*7+3);
    // version comparison
    CHECK(ghKind("1.1.0","1.1.0")==GK_SAME); CHECK(ghKind("1.0.2","1.1.0")==GK_UPDATE); CHECK(ghKind("1.1.0","1.0.2")==GK_DOWNGRADE);
    CHECK(ghKind("1.1.0-dev.12","1.1.0")==GK_SWITCH); CHECK(ghKind("1.1.0","1.1.0-dev.3")==GK_SWITCH);
    CHECK(ghKind("1.1.0-dev.12","1.1.0-dev.13")==GK_UPDATE); CHECK(ghKind("1.1.0-dev.13","1.1.0-dev.12")==GK_DOWNGRADE);
    CHECK(ghKind("1.0.2","1.1.0-dev.1")==GK_UPDATE); CHECK(ghKind("1.1.0-dev.5","1.0.9")==GK_DOWNGRADE); CHECK(ghKind("weird","1.0.0")==GK_SWITCH);

    ESP.restarted=false; WiFi.autoJoin=false; WiFi.st=WL_DISCONNECTED; Preferences::db().erase("wssid"); Preferences::db().erase("wpass");
    // no saved network: tells you to use WIFI MODE first
    uiGo(UI_SETTINGS,9); run(60); tick(2); shot("s_fw_menurow.ppm"); CHECK(ui.col[1]==BC_GREEN && !strcmp(ui.lbl[1],"CHECK"));
    right(); CHECK(ui.mode==UI_FW && fwUi.state==FW_ERR && strstr(fwUi.msg,"NO WIFI SAVED")); run(60); tick(2); shot("s_fw_nowifi.ppm");
    right(); CHECK(ui.mode==UI_SETTINGS && ui.cursor==9);                                   // any button goes back

    prefs.putString("wssid","HomeNet"); prefs.putString("wpass","secret pw");
    WiFi.autoJoin=true; fwChanSel=0; gm=GhMock(); gm.apiBody=rel("1.1.1",data.size(),shaHex(data)); gm.dl=data;
    // up to date
    { std::string b=gm.apiBody; gm.apiBody=rel("1.1.0",data.size(),""); right(); run(300); tick(2); CHECK(fwUi.state==FW_SAME); shot("s_fw_same.ppm"); right(); CHECK(ui.mode==UI_SETTINGS); gm.apiBody=b; }
    // update available (STABLE channel asks for the latest release)
    right(); run(300); tick(2);
    CHECK(ui.mode==UI_FW && fwUi.state==FW_AVAIL && fwUi.kind==GK_UPDATE && !strcmp(fwUi.cur,"1.1.0") && !strcmp(fwUi.nw,"1.1.1"));
    CHECK(gm.lastApiUrl.find("/releases/latest")!=std::string::npos && WiFi.lastSsid=="HomeNet");
    CHECK(ui.col[0]==BC_RED && !strcmp(ui.lbl[0],"CANCEL") && ui.col[1]==BC_GREEN && !strcmp(ui.lbl[1],"UPDATE")); shot("s_fw_avail.ppm");
    left(); CHECK(ui.mode==UI_SETTINGS && ui.cursor==9 && gm.dlCalls==0);                   // cancel: nothing downloaded
    // confirm screen: a single press cancels
    right(); run(300); CHECK(fwUi.state==FW_AVAIL); right(); CHECK(fwUi.state==FW_CONFIRM); run(100); tick(2); shot("s_fw_confirm0.ppm");
    b2=true; run(600); b2=false; run(60); CHECK(ui.mode==UI_SETTINGS && gm.dlCalls==0);
    // ...and so does letting go before 3 seconds
    right(); run(300); right(); run(100); CHECK(fwUi.state==FW_CONFIRM);
    b1=true; b2=true; run(1500); tick(2); CHECK(fwUi.state==FW_CONFIRM && fwUi.hold>30 && fwUi.hold<70); shot("s_fw_confirm1.ppm"); b2=false; run(100); b1=false; run(60);
    CHECK(ui.mode==UI_SETTINGS && gm.dlCalls==0 && !Update.run);
    // pressing both within the same moment and holding 3 seconds installs
    right(); run(300); right(); run(100); CHECK(fwUi.state==FW_CONFIRM);
    Update.total=0; b1=true; b2=true; run(3100); b1=false; b2=false;
    CHECK(fwUi.state==FW_DONE || ESP.restarted); CHECK(gm.dlCalls==1 && Update.total==data.size() && !Update.run); tick(2); shot("s_fw_done.ppm");
    run(2500); CHECK(ESP.restarted);
    // bad downloads leave the current firmware alone
    auto toConfirm=[&](){ ESP.restarted=false; uiGo(UI_SETTINGS,9); run(60); right(); run(300); right(); run(100); };
    auto hold3=[&](){ b1=true; b2=true; run(3300); b1=false; b2=false; run(100); };
    toConfirm(); gm.dlHeaderLen=(long)data.size()-1; gm.dlCalls=0; Update.total=0; hold3(); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"SIZE") && Update.total==0 && !ESP.restarted); tick(2); shot("s_fw_err.ppm");
    gm.dlHeaderLen=-1; gm.apiBody=rel("1.1.1",data.size(),std::string(64,'0'));
    toConfirm(); hold3(); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"CHECKSUM") && !Update.run && !ESP.restarted);
    gm.apiBody=rel("1.1.1",data.size(),shaHex(data)); gm.dropAt=true; gm.dropAfter=50000;
    toConfirm(); hold3(); run(20000); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"CONNECTION LOST") && !Update.run && !ESP.restarted);
    gm.dropAt=false;
    Update.failBegin=true; toConfirm(); hold3(); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"START THE UPDATE")); Update.failBegin=false;
    // answers from GitHub that are not what we expect
    gm.apiCode=404; fwChanSel=1; uiGo(UI_SETTINGS,9); run(60); right(); run(300); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"NO DEV BUILD") && gm.lastApiUrl.find("/releases/tags/dev")!=std::string::npos);
    gm.apiCode=403; fwChanSel=0; uiGo(UI_SETTINGS,9); run(60); right(); run(300); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"GITHUB ANSWERED 403"));
    gm.apiCode=200; gm.apiBody="{\"assets\":[]}"; uiGo(UI_SETTINGS,9); run(60); right(); run(300); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"NO FIRMWARE FILE"));
    // one dropped connection is retried automatically
    gm.apiBody=rel("1.1.1",data.size(),shaHex(data)); gm.tlsFailN=1; gm.apiCalls=0; uiGo(UI_SETTINGS,9); run(60); right(); run(400); CHECK(fwUi.state==FW_AVAIL && gm.tlsFailN==0); left();
    gm.tlsFailN=2; uiGo(UI_SETTINGS,9); run(60); right(); run(400); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"SECURE")); gm.tlsFailN=0; right();
    // the release answer cut off on the way: reported with how much arrived, checked once more, then shown as an error
    gm.apiDropAfter=0; gm.apiCalls=0; uiGo(UI_SETTINGS,9); run(60); right(); run(4000); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"NO FIRMWARE FILE") && gm.apiCalls==2);
    { char want[40]; snprintf(want,sizeof want,"GOT 0 OF %d BYTES",(int)gm.apiBody.size()); CHECK(!strcmp(fwUi.detail,want)); }   // fwFail() moves the detail to the screen
    gm.apiDropAfter=-1; right();
    gm.apiBody=rel("1.1.1",50,""); uiGo(UI_SETTINGS,9); run(60); right(); run(300); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"FILE SIZE"));
    gm.apiBody=rel("1.1.1",data.size(),shaHex(data));
    // DNS cannot find GitHub / the secure connection is refused: the reason is shown under the message
    WiFi.dnsFail=true; uiGo(UI_SETTINGS,9); run(60); right(); run(300); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"DNS") && strstr(fwUi.detail,"192.168.18.1")); tick(2); shot("s_fw_dns.ppm"); WiFi.dnsFail=false;
    gm.tlsFail=1; uiGo(UI_SETTINGS,9); run(60); right(); run(300); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"SECURE CONNECTION FAILED (-1)") && strstr(fwUi.detail,"CERTIFICATE VERIFICATION")); tick(2); shot("s_fw_tls.ppm");
    uiGo(UI_RUN,0); gm.tlsFail=0;
    // wifi that never joins
    WiFi.autoJoin=false; WiFi.st=WL_DISCONNECTED; uiGo(UI_SETTINGS,9); run(60); right(); run(300); CHECK(fwUi.state==FW_JOIN); tick(2); shot("s_fw_join.ppm"); run(21000); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"COULDN'T JOIN"));
    // cancelling while it joins
    uiGo(UI_SETTINGS,9); run(60); right(); run(300); CHECK(fwUi.state==FW_JOIN); left(); CHECK(ui.mode==UI_SETTINGS);
    // DEV channel: a switch to the same number is offered, labelled SWITCH
    WiFi.autoJoin=true; fwChanSel=1; gm.apiBody=rel("1.1.0",data.size(),shaHex(data)); gm.dlCalls=0;
    uiGo(UI_SETTINGS,9); run(60); tick(2); CHECK(!strcmp(ui.lbl[1],"CHECK")); right(); run(300); tick(2); CHECK(fwUi.state==FW_SAME);        // same text = up to date
    strcpy(fwUi.cur,"1.1.0-dev.9"); gm.apiBody=rel("1.1.0",data.size(),shaHex(data));
    left(); fwChanSel=0;
    // ---- the web page
    uiGo(UI_SETTINGS,8); run(60); right(); run(300); CHECK(ui.mode==UI_UPDATE && upUi.state==UP_READY);
    gm.apiBody=rel("1.1.1",data.size(),shaHex(data)); gm.dlCalls=0; Update.total=0;
    upServer.req("GET","/api/state"); CHECK(upServer.body.find("\"chan\":0")!=std::string::npos);
    { FILE*f=fopen("/tmp/state.json","wb"); fwrite(upServer.body.data(),1,upServer.body.size(),f); fclose(f); upServer.req("GET","/"); f=fopen("/tmp/page.html","wb"); fwrite(upServer.body.data(),1,upServer.body.size(),f); fclose(f); upServer.req("GET","/api/nets"); f=fopen("/tmp/nets.json","wb"); fwrite(upServer.body.data(),1,upServer.body.size(),f); fclose(f); }
    upServer.req("GET","/"); CHECK(upServer.body.find("Check for updates")!=std::string::npos && upServer.body.find("Update from GitHub")!=std::string::npos && upServer.body.find("Upload and restart")!=std::string::npos);
    { int e0=MDNS.ends;
    upServer.req("GET","/api/fwcheck"); CHECK(upServer.body.find("\"ok\":1")!=std::string::npos && upServer.body.find("\"nw\":\"1.1.1\"")!=std::string::npos && upServer.body.find("\"kind\":1")!=std::string::npos);
    CHECK(MDNS.ends==e0+1 && MDNS.on && !ledHold); }                // mDNS paused for the check and back on; LED task released
    CHECK(!gm.apiHold);                                              // the LED task keeps running through the check (its handshake blocks the loop 2-3 s)
    upServer.args["c"]="1"; upServer.req("POST","/api/fwchan"); CHECK(fwChanSel==1 && Preferences().getUChar("fwchan",0)==1); upServer.req("GET","/api/state"); CHECK(upServer.body.find("\"chan\":1")!=std::string::npos);
    upServer.req("POST","/api/fwinstall"); CHECK(upServer.code==400);                      // channel changed: must check again first
    upServer.req("GET","/api/fwcheck"); CHECK(gm.lastApiUrl.find("tags/dev")!=std::string::npos);
    upServer.args["c"]="0"; upServer.req("POST","/api/fwchan"); upServer.req("GET","/api/fwcheck"); CHECK(upServer.body.find("\"ok\":1")!=std::string::npos);
    upServer.req("POST","/api/fwinstall"); CHECK(upServer.code==200 && upServer.body=="OK");
    { char v[28]=""; prefs.getString("fwauto",v,sizeof(v)); CHECK(!strcmp(v,"1.1.1")); }
    ESP.restarted=false; run(2000); CHECK(ESP.restarted);                                    // the unit restarts...
    // ...and at power-up goes straight to the update screens and installs that version without the confirm screen
    // (the real power-up path: no boot show, so the display task does not bake the UFO saucer or animate during the download)
    cfg.theme=THEME_UFO; ui.bootStage=0; uiGo(UI_RUN,0);
    gm.dlCalls=0; Update.total=0; WiFi.autoJoin=true; bootStart(); CHECK(fwQuickBoot && ui.bootStage==0 && ui.mode==UI_FW && fwUi.state==FW_JOIN);
    cfg.theme=THEME_DEFAULT;
    { char v[28]=""; prefs.getString("fwauto",v,sizeof(v)); CHECK(!v[0]); }                // once only
    run(600); CHECK(gm.dlCalls==1 && Update.total==data.size() && fwUi.state==FW_DONE);
    ESP.restarted=false; run(3000); CHECK(ESP.restarted);
    // a normal power-up (no request) still plays the boot show
    uiGo(UI_RUN,0); bootStart(); CHECK(!fwQuickBoot && ui.bootStage==1 && ui.mode==UI_RUN); ui.bootStage=0;
    // a different version than the page showed (a newer one appeared meanwhile): asks as usual instead of installing blindly
    uiGo(UI_RUN,0); prefs.putString("fwauto","1.0.9"); gm.dlCalls=0; fwAutoBoot(); run(600); CHECK(fwUi.state==FW_AVAIL && gm.dlCalls==0);
    // nothing newer: just says so
    uiGo(UI_RUN,0); prefs.putString("fwauto","1.1.1"); { std::string b=gm.apiBody; gm.apiBody=rel("1.1.0",data.size(),""); fwAutoBoot(); run(600); CHECK(fwUi.state==FW_SAME && gm.dlCalls==0); gm.apiBody=b; }
    // no request pending: nothing happens
    uiGo(UI_RUN,0); fwAutoBoot(); CHECK(ui.mode==UI_RUN);
    // a failing auto install reports why and stays put
    uiGo(UI_RUN,0); prefs.putString("fwauto","1.1.1"); gm.dlHeaderLen=(long)data.size()-1; fwAutoBoot(); run(600); CHECK(fwUi.state==FW_ERR && strstr(fwUi.msg,"SIZE")); gm.dlHeaderLen=-1;
    right(); uiGo(UI_RUN,0);
    // back to the web page for the hotspot case
    uiGo(UI_SETTINGS,8); run(60); right(); run(300); WiFi.autoJoin=true;
    // in hotspot mode there is no internet to ask
    gm.dlHeaderLen=-1; upApStart(); upServer.req("GET","/api/fwcheck"); CHECK(upServer.body.find("\"ok\":0")!=std::string::npos && upServer.body.find("HOME NETWORK")!=std::string::npos);
    ESP.restarted=false; both(); CHECK(ESP.restarted); uiGo(UI_RUN,0); WiFi.autoJoin=false; fwChanSel=0; printf("github tests reached the end\n");
  }
printf("pushes=%ld fails=%d\n",fbPush,fails); return fails;
}
