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
const char *const levels[] = { "EASY", "MEDIUM", "HARD", "PRO" };

uint8_t fb[SCR_H][SCR_W];
int key_pressed(int k){return press==k;}
int key_held(int k){return press==k;}
int confirm_pressed(void){return press==K_A;}
"""
tests={
'tennis':"""
tennis_start();assert(player_serves && by==PY-4 && vy==0 && py==PY);
press=K_LEFT;tennis_update();assert(bx==px);press=-1;
for(int t=0;t<120;t++)tennis_update();assert(vy==0);
press=K_A;tennis_update();assert(vy==-LV[difficulty].serve && serve_timer==-1);press=-1;
/* baseline return after the bounce */
bx=px;by=PY-4;vx=0;vy=3;bounced=1;lob=0;
tennis_update();assert(vy>0);press=K_A;tennis_update();assert(vy<0);press=-1;
/* run to the net and volley before the bounce */
for(int t=0;t<60;t++){press=K_UP;tennis_update();}
assert(py==PY_MIN);press=-1;recovery=0;
bx=px;by=py-6;vx=0;vy=3;bounced=0;lob=0;hit_y=CPU_Y;
press=K_A;tennis_update();assert(vy<0 && flash && flash[0]=='V');press=-1;
/* a lob can't be hit before it lands */
recovery=0;bx=px;by=py-6;vx=0;vy=2;bounced=0;lob=1;
press=K_A;tennis_update();assert(vy>0);press=-1;
bx=CL-12;vx=-1;vy=-2;tennis_update();assert(cscore==1 && pscore==0);
assert(!player_serves && by==CPU_Y+4 && bx==cx && py==PY);
for(int t=1;t<TICK_HZ;t++)tennis_update();assert(vy==0);
tennis_update();assert(vy==LV[difficulty].serve);
bx=CR+11;vx=1;vy=2;tennis_update();assert(pscore==1);
assert(player_serves && bx==px && by==PY-4 && vy==0);
press=K_A;tennis_update();by=CB;bx=CL+8;vx=0;vy=3;press=-1;tennis_update();assert(cscore==2);
""",
'hoops':"""
hoops_start();assert(pdir==LV[difficulty].meter && sx>=LV[difficulty].far && sx<=LV[difficulty].near);
phase=FLIGHT;bx=BOARD_X-1;by=30;vx=4;vy=0;
hoops_update();assert(phase==SHOW && made==0 && !strcmp(msg,"OUT OVER BOARD"));
timer=1;hoops_update();assert(shot==1 && phase==READY);
phase=FLIGHT;bx=BOARD_X-BALL_R-1;by=70;vx=4;vy=0;hoops_update();assert(vx<0 && phase==FLIGHT);
""",
'soccer':"""
soccer_start();assert(phase==WAIT);
/* pressing before the whistle */
press=K_A;soccer_update();press=-1;
if(LV[difficulty].early==2){assert(phase==SHOW && goals==0);timer=1;soccer_update();assert(defending);defending=0;reset_shot();}
else assert(phase==WAIT);
while(phase==WAIT)soccer_update();
assert(phase==AIM_X && whistle_flash>0);
press=K_A;soccer_update();assert(phase==AIM_Y);
soccer_update();assert(phase==FLY);press=-1;aim_x=80;aim_y=58;dive=STAND;dive_at=0;
while(phase==FLY)soccer_update();assert(goals==1);timer=1;soccer_update();
assert(defending && phase==WAIT);
while(phase==WAIT)soccer_update();assert(phase==RUNUP);
aim_x=100;aim_y=100;
while(phase==RUNUP)soccer_update();assert(phase==FLY);
press=K_LEFT;soccer_update();press=-1;assert(dive==DIVE_L);
while(phase==FLY)soccer_update();assert(opponent==0);
/* standing still lets a corner shot in */
timer=1;soccer_update();defending=1;reset_shot();
while(phase!=FLY)soccer_update();aim_x=100;aim_y=100;
while(phase==FLY)soccer_update();assert(opponent==1);
/* a shot clock that runs out wastes the kick */
if(LV[difficulty].shot_clock){defending=0;reset_shot();while(phase==WAIT)soccer_update();
 while(phase==AIM_X)soccer_update();assert(phase==SHOW && !last_goal);}
shot=4;goals=opponent=3;defending=1;phase=SHOW;timer=1;assert(soccer_update()==0 && shot==5 && !defending);
defending=1;phase=SHOW;goals=4;timer=1;assert(soccer_update()==1);
""",
'dash':"""
dash_start();assert(top[0]>=LV[difficulty].cpu && top[0]<=LV[difficulty].cpu+0.31f);
for(int t=0;t<100;t++)dash_update();press=K_LEFT;dash_update();press=-1;
assert(!!frozen==!!LV[difficulty].false_start);
while(count)dash_update();
"""}
with tempfile.TemporaryDirectory() as td:
 for game,body in tests.items():
  f=Path(td)/'test.c';exe=Path(td)/(game+'.exe')
  f.write_text(common+'\n#include "'+game+'.c"\nint main(void){for(difficulty=EASY;difficulty<=PRO;difficulty++){press=-1;'+body+'}return 0;}')
  subprocess.run([gcc,'-std=gnu99','-O2','-I',src,f,src/'gfx.c','-lm','-o',exe],check=True)
  subprocess.run([exe],check=True)
  print(game,'PASS')

