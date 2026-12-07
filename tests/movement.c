#include "input.c"
#include <assert.h>
unsigned long g_tick;
int main(void){
    int fd[2], i;
    unsigned char up=0x81, none=0x80;
    assert(pipe(fd)==0 && dup2(fd[0],0)==0);
    fcntl(0,F_SETFL,O_NONBLOCK);
    for(i=0;i<90;i++){
        if(i%3==0)assert(write(fd[1],&up,1)==1);
        input_poll();
        assert(key_held(K_UP) && key_pressed(K_UP)==(i==0));
    }
    assert(write(fd[1],&none,1)==1);
    input_poll();assert(!key_held(K_UP));
    assert(write(fd[1],&up,1)==1);
    input_poll();assert(key_pressed(K_UP));
    for(i=0;i<30;i++)input_poll();
    assert(!key_held(K_UP));
    puts("Held movement, release, and disconnect checks passed");
    return 0;
}