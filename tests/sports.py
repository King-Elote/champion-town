from pathlib import Path
import os,tempfile,subprocess
src = Path(__file__).resolve().parents[1] / 'src'
gcc = os.environ.get('CC', 'gcc')
common="""
#include <assert.h>
#include <string.h>
#include "game.h"
void audio_play(int sound){(void)sound;}
int difficulty, press;
void records_finish(int g, int a, int b, int w){(void)g;(void)a;(void)b;(void)w;}
char g_result[96];
unsigned long g_tick;
uint8_t fb[SCR_H][SCR_W];
int key_pressed(int k){return press==k;}
int key_held(int k){return press==k;}
int confirm_pressed(void){return press==K_A;}
"""
tests={
'tennis':"""
tennis_start();assert(player_serves && by==PY-4 && vy==0);
press=K_LEFT;tennis_update();assert(bx==px);press=-1;
for(int t=0;t<120;t++)tennis_update();assert(vy==0);
press=K_A;tennis_update();assert(vy==-1.8f && serve_timer==-1);press=-1;
bx=px;by=PY-4;vx=0;vy=3;
tennis_update();assert(vy>0);press=K_A;tennis_update();assert(vy<0);
bx=CL;vx=-1;tennis_update();assert(cscore==1 && pscore==0);
assert(!player_serves && by==CPU_Y+4 && bx==cx);
for(int t=1;t<TICK_HZ;t++)tennis_update();assert(vy==0);
tennis_update();assert(vy==1.8f);
bx=CR;vx=1;vy=2;tennis_update();assert(pscore==1);
assert(player_serves && bx==px && by==PY-4 && vy==0);
press=K_A;tennis_update();by=CB;bx=CL+8;vx=0;vy=3;press=-1;tennis_update();assert(cscore==2);
""",
'hoops':"""
hoops_start();assert(pdir==0.9f+0.4f*difficulty);phase=FLIGHT;bx=BOARD_X-1;by=30;vx=4;vy=0;
hoops_update();assert(phase==SHOW && made==0 && !strcmp(msg,"OUT OVER BOARD"));
timer=1;hoops_update();assert(shot==1 && phase==READY);
phase=FLIGHT;bx=BOARD_X-BALL_R-1;by=70;vx=4;vy=0;hoops_update();assert(vx<0 && phase==FLIGHT);
""",
'soccer':"""
soccer_start();press=K_A;soccer_update();assert(phase==AIM_Y);
soccer_update();assert(phase==FLY);aim_x=80;aim_y=58;
while(phase==FLY)soccer_update();assert(goals==1);timer=1;soccer_update();
assert(defending && phase==DEFEND);aim_x=105;press=K_LEFT;soccer_update();
assert(ktarget==105);press=K_A;soccer_update();while(phase==FLY)soccer_update();
assert(opponent==0);shot=4;goals=opponent=3;timer=1;assert(soccer_update()==0 && shot==5 && !defending);
defending=1;phase=SHOW;goals=4;timer=1;assert(soccer_update()==1);
""",
'dash':"""
dash_start();assert(top[0]>=6.4f+0.8f*difficulty && top[0]<=6.71f+0.8f*difficulty);
"""}
with tempfile.TemporaryDirectory() as td:
 for game,body in tests.items():
  f=Path(td)/'test.c';exe=Path(td)/(game+'.exe')
  f.write_text(common+'\n#include "'+game+'.c"\nint main(void){for(difficulty=EASY;difficulty<=PRO;difficulty++){press=-1;'+body+'}return 0;}')
  subprocess.run([gcc,'-std=gnu99','-O2','-I',src,f,src/'gfx.c','-lm','-o',exe],check=True)
  subprocess.run([exe],check=True)
  print(game,'PASS')

