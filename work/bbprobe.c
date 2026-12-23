#include <stdlib.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
static int rd(int fd,int a,int r,unsigned char*o){
    unsigned char b=r; struct i2c_msg m[2]={{a,0,1,&b},{a,I2C_M_RD,1,o}};
    struct i2c_rdwr_ioctl_data d={m,2};
    return ioctl(fd,I2C_RDWR,&d)<0?-errno:0;
}
int main(int argc,char**argv){
    int bus=atoi(argv[1]);
    char p[32]; snprintf(p,sizeof(p),"/dev/i2c-%d",bus);
    int fd=open(p,O_RDWR);
    if(fd<0){perror("open");return 1;}
    int addrs[]={0x34,0x18,0x35,0x2b,0x52};
    for(unsigned i=0;i<5;i++){unsigned char v=0xEE;int r=rd(fd,addrs[i],0,&v);
        printf("bus%d addr0x%02x: %s val=0x%02x\n",bus,addrs[i],r==0?"OK":strerror(-r),v);}
    return 0;
}
