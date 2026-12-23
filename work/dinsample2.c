#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <stdint.h>
int main(void){
    int fd=open("/dev/mem",O_RDONLY);
    if(fd<0){perror("open");return 1;}
    volatile uint32_t *p=mmap(NULL,4096,PROT_READ,MAP_SHARED,fd,0x10005240UL&~0xFFFUL);
    if(p==MAP_FAILED){perror("mmap");return 1;}
    p+=(0x240)/4;
    long low[4]={0};
    for(long i=0;i<3000000;i++){uint32_t v=*p;
        if(!(v&(1u<<18)))low[0]++;
        if(!(v&(1u<<19)))low[1]++;
        if(!(v&(1u<<26)))low[2]++;
        if(!(v&(1u<<27)))low[3]++;
    }
    printf("i2c1_scl_low=%ld i2c1_sda_low=%ld i2c5_scl_low=%ld i2c5_sda_low=%ld\n",low[0],low[1],low[2],low[3]);
    return 0;
}
