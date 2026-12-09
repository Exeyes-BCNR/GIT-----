#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <math.h>

int fd;
uint8_t seq_num = 1;

uint16_t judge_crc(const uint8_t* data,size_t len){
    uint16_t crc=0xFFFF;
    for(size_t i=0;i<len;i++){
        crc^=(uint16_t)data[i]<<8;
        for(int j=0;j<8;j++){
            if(crc&0x8000){
                crc=(crc<<1)^0x1021;
            }else{
                crc<<=1;
            }
        }
    }
    return crc;
}

int chushihua_server(){
    fd = open("/dev/pts/0", O_RDWR | O_NOCTTY | O_NDELAY);
    if (fd == -1) {
        perror("open_port: Unable to open /dev/ttyUSB0");
        return -1;
    }

    struct termios options;
    tcgetattr(fd, &options);
    cfsetispeed(&options, B115200);
    cfsetospeed(&options, B115200);
    options.c_cflag |= (CLOCAL | CREAD);
    options.c_cflag &= ~PARENB;
    options.c_cflag &= ~CSTOPB;
    options.c_cflag &= ~CSIZE;
    options.c_cflag |= CS8;
    options.c_lflag &= ~CREAD | CLOCAL;
    tcsetattr(fd, TCSANOW, &options);

    return 0;
}
int receive_frame(uint8_t* readtype,uint8_t* readdata,uint8_t* read_len){
    uint8_t buffer[1024];
    ssize_t bytes_read = read(fd, buffer, sizeof(buffer));
    if (bytes_read < 0) {
        perror("Error reading from serial port");
        return -1;
    } 
    for(ssize_t i = 0; i < bytes_read; i++){
        if(buffer[i] == 0xA5 && buffer[i+1] == 0x5A){
            uint8_t type = buffer[i+3];
            uint8_t len = buffer[i+5];
            if(i+8+len <= bytes_read){
                *readtype = type;
                *read_len = len;
                memcpy(readdata, &buffer[i+6], len);
                return 1;
            }
        }
    }
    return 0;
}
int sent_cmd(uint8_t type, const uint8_t* data, uint8_t len, uint8_t* r_type, uint8_t* r_data, uint8_t* r_len){
    uint8_t frame[64];
    frame[0] = 0xA5;
    frame[1] = 0x5A;
    frame[2] = 0x03;
    frame[3] = type;
    frame[4] = seq_num++;
    frame[5] = len;

    uint8_t crc_payload[64];
    crc_payload[0] = 0x03;
    crc_payload[1] = type;
    crc_payload[2] = frame[4];
    crc_payload[3] = len;
    if(len > 0) memcpy(&crc_payload[4], data, len);

    uint16_t crc = judge_crc(crc_payload, 4 + len);

    if(len > 0) memcpy(&frame[6], data, len);
    frame[6 + len] = crc & 0xFF;
    frame[7 + len] = (crc >> 8) & 0xFF;

    tcflush(fd, TCIFLUSH);
    write(fd, frame, 8 + len);

    for(int retry = 0; retry < 5; retry++){
        if(receive_frame(r_type, r_data, r_len)) return 1;
        usleep(100000);
    }
    return 0;
}
int main(){
    if(chushihua_server() != 0){
        return -1;
    }
    uint8_t readtype, readdata[64], read_len;
    sent_cmd(0x01, NULL, 0, &readtype, readdata, &read_len);
    uint16_t map_id,limit;
    float angle_1,angle_2,angle_3,speed;
    memcpy(&map_id,&readdata[0], 2);
    memcpy(&limit,&readdata[2], 2);
    memcpy(&angle_1,&readdata[6], 4);
    memcpy(&angle_2,&readdata[10], 4);
    memcpy(&angle_3,&readdata[14], 4);
    memcpy(&speed,&readdata[18], 4);
    float targets[3]={angle_1,angle_2,angle_3};
    for(int i=0;i<3;i++){
        int found = 0;
        for(int change=-30;change<=30;change++){
            float scan_angle=fomd(targets[i]+change*0.5f+360.0f,360.0f);
            uint8_t send_data[4];
            memcpy(send_data,&scan_angle,4);
            sent_cmd(0x02,send_data,4,&readtype,readdata,&read_len);
            if(send_cmd(0x02,NULL,0,&readtype,readdata,&read_len) && readtype == 0x82){
                unit16_t sample_num;
                float current_angle,target_angle;
                unit16_t i1,i2,i3;
                memcpy(&sample_num,&readdata[0],2);
                memcpy(&current_angle,&readdata[2],4);
                memcpy(&target_angle,&readdata[6],4);
                memcpy(&i1,&readdata[10],2);
                memcpy(&i2,&readdata[12],2);
                memcpy(&i3,&readdata[14],2);    
                uint16_t insensitys[3]={i1,i2,i3};
                if(insensitys[i]>=limit){
                    uint8_t final_data[4];
                    int idx=0;
                    final_data[idx++]=1;
                    final_data[idx++]=sample_num&0xFF;
                    final_data[idx++]=(sample_num>>8)&0xFF;
                    final_data[idx++]=i+1;
                    memcpy(&final_data[idx],&scan_angle,4);
                    idx+=4;
                    final_data[idx++]=insensitys[i]&0xFF;
                    final_data[idx++]=(insensitys[i]>>8)&0xFF;
                    if(sent_cmd(0x03,final_data,idx,&readtype,readdata,&read_len) && readtype==0x83){
                        found = 1;
                        break;
                    }
                }
            }
        }
    }
    if(sendt_cmd(0x04,NULL,0,&readtype,readdata,&read_len) && readtype==0x80){
        printf("yes");
    }else{
        printf("no");
    }
    close(fd);
    return 0;
}