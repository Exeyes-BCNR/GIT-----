#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <math.h>
#include <errno.h>

int fd=-1;
uint8_t seq_num = 1;
uint8_t rx_buffer[2048];
int rx_len = 0;
uint8_t expected_seq = 0;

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
    fd = open("/dev/pts/0", O_RDWR | O_NOCTTY | O_NONBLOCK);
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
    options.c_cc[VMIN] = 0;
    options.c_cc[VTIME] = 0;
    tcsetattr(fd, TCSANOW, &options);
    return 0;
}
int receive_frame(uint8_t* readtype, uint8_t* readdata, uint8_t* read_len) {
    uint8_t temp[256];
    ssize_t n = read(fd, temp, sizeof(temp));
    if (n > 0) {
        if (rx_len + n < 2048) {
            memcpy(rx_buffer + rx_len, temp, n);
            rx_len += n;
        }
    }
    while (rx_len >= 2) {
        if (rx_buffer[0] != 0xA5 || rx_buffer[1] != 0x5A) {
            memmove(rx_buffer, rx_buffer + 1, rx_len - 1);
            rx_len--;
            continue;
        }
        if (rx_len < 8) return 0;
        uint8_t len = rx_buffer[5];
        if (rx_len < 8 + len) return 0;
        uint16_t calc = judge_crc(&rx_buffer[2], 4 + len);
        uint16_t recv = rx_buffer[6 + len] | (rx_buffer[7 + len] << 8);
        if (calc == recv && rx_buffer[4] == expected_seq) {
            *readtype = rx_buffer[3];
            *read_len = len;
            if (len > 0) memcpy(readdata, &rx_buffer[6], len);
            memmove(rx_buffer, rx_buffer + 8 + len, rx_len - (8 + len));
            rx_len -= (8 + len);
            return 1;
        } else {
            memmove(rx_buffer, rx_buffer + 1, rx_len - 1);
            rx_len--;
        }
    }
    return 0;
}
int sent_cmd(uint8_t type, const uint8_t* data, uint8_t len, uint8_t* r_type, uint8_t* r_data, uint8_t* r_len) {
    uint8_t frame[72];
    uint8_t crc_buf[68];
    frame[0] = 0xA5; 
    frame[1] = 0x5A; 
    frame[2] = 0x03; 
    frame[3] = type;
    frame[4] = seq_num++; 
    frame[5] = len;
    crc_buf[0] = 0x03; 
    crc_buf[1] = type; 
    crc_buf[2] = frame[4];
     crc_buf[3] = len;
    if (len > 0) memcpy(&crc_buf[4], data, len);
    uint16_t crc = judge_crc(crc_buf, 4 + len);
    if (len > 0) memcpy(&frame[6], data, len);
    frame[6 + len] = crc & 0xFF;
    frame[7 + len] = (crc >> 8) & 0xFF;
    expected_seq = frame[4];
    uint8_t expect_reply = (type == 0x30 || type == 0x40) ? 0x80 : (type | 0x80);
    for (int retry = 0; retry < 4; retry++) {
        write(fd, frame, 8 + len);
        for (int wait = 0; wait < 30; wait++) {
            if (receive_frame(r_type, r_data, r_len)) {
                if (*r_type == expect_reply) return 1;
            }
            usleep(10000);
        }
    }
    return 0;
}
int main(){
    if(chushihua_server() != 0){
        return -1;
    }
    uint8_t readtype, readdata[64], read_len;
    if (!sent_cmd(0x01, NULL, 0, &readtype, readdata, &read_len) || readtype != 0x81) {
        printf("读取失败\n");
        return -1;
    }
    uint16_t limit;
    float targets[3],speed;
    memcpy(&targets[0], &readdata[2], 4);
    memcpy(&targets[1], &readdata[6], 4);
    memcpy(&targets[2], &readdata[10], 4);
    memcpy(&speed, &readdata[14], 4);
    memcpy(&limit, &readdata[18], 2);
    for (int ch = 0; ch < 3; ch++) {
        int found = 0;
        
        for (int off = -15; off <= 15; off++) {
            float scan_angle = targets[ch] + (float)off;
            if (scan_angle < 0.0f) scan_angle += 360.0f;
            if (scan_angle >= 360.0f) scan_angle -= 360.0f;

            uint8_t send_data[4];
            memcpy(send_data, &scan_angle, 4);
            
            if (!sent_cmd(0x20, send_data, 4, &readtype, readdata, &read_len)) continue;

            int stable = 0;
            uint16_t sample_num = 0;
            float meas_angle = 0.0f;
            uint16_t intens[3] = {0, 0, 0};

            for (int w = 0; w < 20; w++) {
                if (sent_cmd(0x02, NULL, 0, &readtype, readdata, &read_len) && readtype == 0x82) {
                    if (readdata[16] == 0) {
                        memcpy(&sample_num, &readdata[0], 2);
                        memcpy(&meas_angle, &readdata[2], 4);
                        memcpy(&intens[0], &readdata[10], 2);
                        memcpy(&intens[1], &readdata[12], 2);
                        memcpy(&intens[2], &readdata[14], 2);
                        stable = 1;
                        break;
                    }
                }
                usleep(50000);
            }

            if (!stable) continue;

            if (intens[ch] >= limit) {
                uint8_t final_data[10];
                int idx = 0;
                final_data[idx++] = 1;
                final_data[idx++] = sample_num & 0xFF;
                final_data[idx++] = (sample_num >> 8) & 0xFF;
                final_data[idx++] = ch + 1;
                memcpy(&final_data[idx], &meas_angle, 4);
                idx += 4;
                final_data[idx++] = intens[ch] & 0xFF;
                final_data[idx++] = (intens[ch] >> 8) & 0xFF;

                if (sent_cmd(0x30, final_data, 10, &readtype, readdata, &read_len) &&
                    readtype == 0x80 && readdata[0] == 0x30 && readdata[1] == 0x00) {
                    found = 1;
                    break;
                }
            }
        }
    }

    if (!sent_cmd(0x03, NULL, 0, &readtype, readdata, &read_len) || readtype != 0x83) {
        printf("查询底账失败\n");
        return -1;
    }

    uint16_t l1, l2, l3;
    memcpy(&l1, &readdata[6], 2);
    memcpy(&l2, &readdata[8], 2);
    memcpy(&l3, &readdata[10], 2);

    if (l1 >= limit && l2 >= limit && l3 >= limit) {
        if (sent_cmd(0x40, NULL, 0, &readtype, readdata, &read_len)) {
            if (readtype == 0x80 && readdata[1] == 0x00) {
                printf("星门开启成功！\n");
            } else {
                printf("启门失败，状态码 %02X\n", readdata[1]);
            }
        }
    } else {
        printf("留档光强未达标，拒绝开门。\n");
    }
    close(fd);
    return 0;
}