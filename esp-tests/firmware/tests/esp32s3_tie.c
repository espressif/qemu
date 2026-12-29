#include <stdint.h>
#include <stdio.h>

#define QEMU_ALIGNED(X) __attribute__((aligned(X)))

typedef union {
    int8_t s8[16] QEMU_ALIGNED(16);
    uint8_t u8[16];
    int16_t s16[8];
    uint16_t u16[8];
    uint32_t u32[4];
    int32_t  s32[4];
    uint64_t u64[2];
} Q_reg;

typedef union {
    uint8_t u8[20];
} ACCQ_reg;

typedef struct CPUXtensaEsp32s3State_s {
    Q_reg Q[8]; /* Active Q registers.*/
    ACCQ_reg ACCQ[2];
    Q_reg  UA_STATE;
    int64_t ACCX;
    uint8_t SAR_BYTE;
    uint8_t fft_width;
    uint8_t gpio_out;
    Q_reg  temp; // used as temp register for EE.FFT.AMS.S16.LD.INCP.UAUP operation
} CPUXtensaEsp32s3State;

typedef struct QACC_reg_s {
    union {
        int  s20[8];
        unsigned int u20[8];
        uint8_t  u20_8[32];
    };
    union {
        int64_t  s40[4];
        uint64_t u40[4];
        uint8_t  u40_8[32];
    };
} QACC_reg;

void load_qacc(uint8_t*  src, QACC_reg* dest);
void save_qacc20(QACC_reg* src, uint8_t* dest);
void save_qacc40(QACC_reg* src, uint8_t* dest);

void load_qacc(uint8_t* src, QACC_reg* dest)
{
    for (int i = 0 ; i < 4 ; i++) {
        dest->s20[0 + i * 2] = ((((uint32_t)src[2 + i * 5]) << 16) | (((uint32_t)src[1 + i * 5]) << 8) | ((uint32_t)src[0 + i * 5])) << 12;
        dest->s20[0 + i * 2] = dest->s20[0 + i * 2] >> 12;

        dest->s20[1 + i * 2] = ((((uint32_t)src[4 + i * 5]) << 12) | (((uint32_t)src[3 + i * 5]) << 4) | ((uint32_t)src[2 + i * 5] >> 4)) << 12;
        dest->s20[1 + i * 2] = dest->s20[1 + i * 2] >> 12;
    }

    for (int i = 0 ; i < 4 ; i++) {
        dest->s40[i] = ((((uint64_t)src[4 + i * 5]) << 32) | (((uint64_t)src[3 + i * 5]) << 24) | (((uint64_t)src[2 + i * 5]) << 16) | (((uint64_t)src[1 + i * 5]) << 8) | ((uint64_t)src[0 + i * 5])) << 24;
        dest->s40[i] = dest->s40[i] >> 24;
    }
}
void save_qacc20(QACC_reg* src, uint8_t* dest)
{
    for (int i = 0; i < 4; i++) {
        dest[0 + i * 5] = (uint8_t)((src->u20[0 + i * 2]) & 0xff);
        dest[1 + i * 5] = (uint8_t)((src->u20[0 + i * 2] >> 8) & 0xff);
        dest[2 + i * 5] = (uint8_t)(((src->u20[0 + i * 2] >> 16) & 0xf) | ((src->u20[1 + i * 2] << 4) & 0xf0));
        dest[3 + i * 5] = (uint8_t)((src->u20[1 + i * 2] >> 4) & 0xff);
        dest[4 + i * 5] = (uint8_t)((src->u20[1 + i * 2] >> 12) & 0xff);
    }
}
void save_qacc40(QACC_reg* src, uint8_t* dest)
{
    for (int i = 0; i < 4; i++) {
        uint8_t* src_ptr = (uint8_t*)&src->u40[i];
        for (int m = 0; m < 5; m++) {
            dest[i * 5 + m] = src_ptr[m];
        }
    }
}

void read_q_reg(int num, void* dest)
{
    if (0 == num) {
        asm("   EE.VST.128.IP     q0, %0, 0" :: "a"(dest));
    }
    if (1 == num) {
        asm("   EE.VST.128.IP     q1, a3, 0");
    }
    if (2 == num) {
        asm("   EE.VST.128.IP     q2, a3, 0");
    }
    if (3 == num) {
        asm("   EE.VST.128.IP     q3, a3, 0");
    }
    if (4 == num) {
        asm("   EE.VST.128.IP     q4, a3, 0");
    }
    if (5 == num) {
        asm("   EE.VST.128.IP     q5, a3, 0");
    }
    if (6 == num) {
        asm("   EE.VST.128.IP     q6, a3, 0");
    }
    if (7 == num) {
        asm("   EE.VST.128.IP     q7, a3, 0");
    }
}
void write_q_reg(int num, void* src)
{
    if (0 == num) {
        asm("   EE.VLD.128.IP     q0, a3, 0");
    }
    if (1 == num) {
        asm("   EE.VLD.128.IP     q1, a3, 0");
    }
    if (2 == num) {
        asm("   EE.VLD.128.IP     q2, a3, 0");
    }
    if (3 == num) {
        asm("   EE.VLD.128.IP     q3, a3, 0");
    }
    if (4 == num) {
        asm("   EE.VLD.128.IP     q4, a3, 0");
    }
    if (5 == num) {
        asm("   EE.VLD.128.IP     q5, a3, 0");
    }
    if (6 == num) {
        asm("   EE.VLD.128.IP     q6, a3, 0");
    }
    if (7 == num) {
        asm("   EE.VLD.128.IP     q7, a3, 0");
    }
}

void read_accx_reg(void* dest)
{
    asm("   rur     a4, accx_0");
    asm("   S32I    a4, a2, 0");
    asm("   rur     a4, accx_1");
    asm("   S32I    a4, a2, 4");
}

void write_accx_reg(void* src)
{

    asm("   l32i     a4, a2, 0");
    asm("   wur      a4, accx_0");
    asm("   l32i     a4, a2, 4");
    asm("   wur      a4, accx_1");

}
void read_qacc_reg(void* dest)
{
    asm("   rur     a4, qacc_l_0");
    asm("   S32I    a4, a2, 0");
    asm("   rur     a4, qacc_l_1");
    asm("   S32I    a4, a2, 4");
    asm("   rur     a4, qacc_l_2");
    asm("   S32I    a4, a2, 8");
    asm("   rur     a4, qacc_l_3");
    asm("   S32I    a4, a2, 12");
    asm("   rur     a4, qacc_l_4");
    asm("   S32I    a4, a2, 16");

    asm("   rur     a4, qacc_h_0");
    asm("   S32I    a4, a2, 20");
    asm("   rur     a4, qacc_h_1");
    asm("   S32I    a4, a2, 24");
    asm("   rur     a4, qacc_h_2");
    asm("   S32I    a4, a2, 28");
    asm("   rur     a4, qacc_h_3");
    asm("   S32I    a4, a2, 32");
    asm("   rur     a4, qacc_h_4");
    asm("   S32I    a4, a2, 36");
}
void write_qacc_reg(void* src)
{
    asm("   l32i     a4, a2, 0");
    asm("   wur      a4, qacc_l_0");
    asm("   l32i     a4, a2, 4");
    asm("   wur      a4, qacc_l_1");
    asm("   l32i     a4, a2, 8");
    asm("   wur      a4, qacc_l_2");
    asm("   l32i     a4, a2, 12");
    asm("   wur      a4, qacc_l_3");
    asm("   l32i     a4, a2, 16");
    asm("   wur      a4, qacc_l_4");

    asm("   l32i     a4, a2, 20");
    asm("   wur      a4, qacc_h_0");
    asm("   l32i     a4, a2, 24");
    asm("   wur      a4, qacc_h_1");
    asm("   l32i     a4, a2, 28");
    asm("   wur      a4, qacc_h_2");
    asm("   l32i     a4, a2, 32");
    asm("   wur      a4, qacc_h_3");
    asm("   l32i     a4, a2, 36");
    asm("   wur      a4, qacc_h_4");
}

CPUXtensaEsp32s3State cpu;

uint8_t data_x[1024] QEMU_ALIGNED(16);
uint8_t data_y[1024] QEMU_ALIGNED(16);
uint8_t data_z[1024] QEMU_ALIGNED(16);
uint8_t data_w[1024] QEMU_ALIGNED(16);

uint8_t temp_data[1024] QEMU_ALIGNED(16);

int8_t* ptr_s8x;
int16_t* ptr_s16x;
uint8_t* ptr_u8x;
uint16_t* ptr_u16x;
int32_t* ptr_s32x;
uint32_t* ptr_u32x;
int64_t* ptr_s64x;
uint64_t* ptr_u64x;

void print_qn(int n)
{
    read_q_reg(n, temp_data);

    printf("q%i = ", n);
    for (int i = 0; i < 16; i++) {
        printf(" 0x%2.2x,", temp_data[i]);
    }
    printf("\n");
}
void print_qn_s16(int n)
{
    int16_t* temp_data_s16 = (int16_t*)temp_data;
    read_q_reg(n, temp_data_s16);

    printf("q%i = ", n);
    for (int i = 0; i < 8; i++) {
        printf(" 0x%4.4x,", temp_data_s16[i]);
    }
    printf("\n");
}

void test_translate_vld_64_s3()
{
    uint8_t* ptr_s8x = (uint8_t*)data_x;
    uint8_t* ptr_s8z = (uint8_t*)data_z;
    asm("  mov    a12, %0" :: "a"(ptr_s8x));

    asm("   ee.vld.l.64.ip     q0, a12, 8");
    asm("   ee.vld.h.64.ip     q0, a12, 8");
    asm("   ee.vld.l.64.ip     q1, a12, 8");
    asm("   ee.vld.h.64.ip     q1, a12, 8");
    asm("   ee.vld.l.64.ip     q2, a12, 8");
    asm("   ee.vld.h.64.ip     q2, a12, 8");
    asm("   ee.vld.l.64.ip     q3, a12, 8");
    asm("   ee.vld.h.64.ip     q3, a12, 8");
    asm("   ee.vld.l.64.ip     q4, a12, 8");
    asm("   ee.vld.h.64.ip     q4, a12, 8");
    asm("   ee.vld.l.64.ip     q5, a12, 8");
    asm("   ee.vld.h.64.ip     q5, a12, 8");
    asm("   ee.vld.l.64.ip     q6, a12, 8");
    asm("   ee.vld.h.64.ip     q6, a12, 8");
    asm("   ee.vld.l.64.ip     q7, a12, 8");
    asm("   ee.vld.h.64.ip     q7, a12, 8");

    read_q_reg(0, &ptr_s8z[0 * 16]);
    read_q_reg(1, &ptr_s8z[1 * 16]);
    read_q_reg(2, &ptr_s8z[2 * 16]);
    read_q_reg(3, &ptr_s8z[3 * 16]);
    read_q_reg(4, &ptr_s8z[4 * 16]);
    read_q_reg(5, &ptr_s8z[5 * 16]);
    read_q_reg(6, &ptr_s8z[6 * 16]);
    read_q_reg(7, &ptr_s8z[7 * 16]);

    asm("  movi    a11, 8");
    asm("   ee.vld.l.64.xp     q0, a12, a11");
    asm("   ee.vld.h.64.xp     q0, a12, a11");
    read_q_reg(0, &ptr_s8z[8 * 16]);
    print_qn(0);
    asm("  movi    a11, 8");
    asm("   ee.vld.l.64.xp     q1, a12, a11");
    asm("   ee.vld.h.64.xp     q1, a12, a11");
    read_q_reg(1, &ptr_s8z[9 * 16]);
    print_qn(1);
    asm("  movi    a11, 8");
    asm("   ee.vld.l.64.xp     q2, a12, a11");
    asm("   ee.vld.h.64.xp     q2, a12, a11");
    read_q_reg(2, &ptr_s8z[10 * 16]);
    print_qn(2);
    asm("  movi    a11, 8");
    asm("   ee.vld.l.64.xp     q3, a12, a11");
    asm("   ee.vld.h.64.xp     q3, a12, a11");
    read_q_reg(3, &ptr_s8z[11 * 16]);
    print_qn(3);
    asm("  movi    a11, 8");
    asm("   ee.vld.l.64.xp     q4, a12, a11");
    asm("   ee.vld.h.64.xp     q4, a12, a11");
    read_q_reg(4, &ptr_s8z[12 * 16]);
    print_qn(4);
    asm("  movi    a11, 8");
    asm("   ee.vld.l.64.xp     q5, a12, a11");
    asm("   ee.vld.h.64.xp     q5, a12, a11");
    read_q_reg(5, &ptr_s8z[13 * 16]);
    print_qn(5);
    asm("  movi    a11, 8");
    asm("   ee.vld.l.64.xp     q6, a12, a11");
    asm("   ee.vld.h.64.xp     q6, a12, a11");
    read_q_reg(6, &ptr_s8z[14 * 16]);
    print_qn(6);
    asm("  movi    a11, 8");
    asm("   ee.vld.l.64.xp     q7, a12, a11");
    asm("   ee.vld.h.64.xp     q7, a12, a11");
    read_q_reg(7, &ptr_s8z[15 * 16]);
    print_qn(7);

    for (int i = 0; i < 16 * 16; i++) {
        if (ptr_s8z[i] != data_x[i]) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i], data_x[i], __LINE__, __FILE__);
        }
    }
}

void test_translate_ld_usar_128_s3(unsigned int a2, unsigned int a3, unsigned int a4, unsigned int a5, unsigned int a6)
{
    uint8_t* ptr_s8x = (uint8_t*)data_x + 4;

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("   ee.ld.128.usar.ip     q0, a12, 16");
    asm volatile("  rur     %0, sar_byte" : "=a"(a2));

    printf("a2 = %i\n", (unsigned int)a2);
    if (a2 != 4) {
        printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", (unsigned int)a2, 4,  __LINE__, __FILE__);
    }

    ptr_s8x = (uint8_t*)data_x + 5;
    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("  movi    a11, 16");
    asm volatile("   ee.ld.128.usar.xp     q1, a12, a11");
    asm volatile("  rur     %0, sar_byte" : "=a"(a3));
    // asm volatile ("  mov     a3, a13");
    print_qn(0);
    print_qn(1);
    printf("a2 = %i, a3 = %i\n", (unsigned int)a2, (unsigned int)a3);
    if (a3 != 5) {
        printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", (unsigned int)a3, 0x05,  __LINE__, __FILE__);
    }
}

// 0 - s20
// 1 - u20
// 2 - s40
// 3 - u40
void print_qacc(int ptype)
{
    read_qacc_reg(data_z);

    QACC_reg q_req_l;
    QACC_reg q_req_h;

    load_qacc(&data_z[0], &q_req_l);
    load_qacc(&data_z[20], &q_req_h);
    if (0 == ptype) {
        printf("Qacc_L: ");
        for (int i = 0; i < 8; i++) {
            printf(" %4.4x,", (unsigned int)q_req_l.s20[i]);
        }
        printf("\n");
        printf("Qacc_H: ");
        for (int i = 0; i < 8; i++) {
            printf(" %4.4x,", (unsigned int)q_req_h.s20[i]);
        }
        printf("\n");
    }
    if (1 == ptype) {
        printf("Qacc_L: ");
        for (int i = 0; i < 8; i++) {
            printf(" %4.4x,", (unsigned int)q_req_l.u20[i]);
        }
        printf("\n");
        printf("Qacc_H: ");
        for (int i = 0; i < 8; i++) {
            printf(" %4.4x,", (unsigned int)q_req_h.u20[i]);
        }
        printf("\n");
    }
    if (2 == ptype) {
        printf("Qacc_L: ");
        for (int i = 0; i < 4; i++) {
            printf(" %8.8x,", (unsigned int)q_req_l.s40[i]);
        }
        printf("\n");
        printf("Qacc_H: ");
        for (int i = 0; i < 4; i++) {
            printf(" %8.8x,", (unsigned int)q_req_h.s40[i]);
        }
        printf("\n");
    }
    if (3 == ptype) {
        printf("Qacc_L: ");
        for (int i = 0; i < 4; i++) {
            printf(" %8.8x,", (unsigned int)q_req_l.u40[i]);
        }
        printf("\n");
        printf("Qacc_H: ");
        for (int i = 0; i < 4; i++) {
            printf(" %8.8x,", (unsigned int)q_req_h.u40[i]);
        }
        printf("\n");
    }
}

void test_translate_ldqa_128_s3(unsigned int a2, unsigned int a3, unsigned int a4, unsigned int a5, unsigned int a6)
{
    uint8_t* ptr_s8x = (uint8_t*)data_x;

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("   ee.ldqa.u8.128.ip     a12, 16");
    print_qacc(0);
    asm volatile("   ee.ldqa.s8.128.ip     a12, -16");
    print_qacc(1);
    asm volatile("   ee.ldqa.u16.128.ip     a12, 16");
    print_qacc(2);
    asm volatile("   ee.ldqa.s16.128.ip     a12, -16");
    print_qacc(3);

    asm volatile("  movi    a11, 16");
    asm volatile("   ee.ldqa.u8.128.xp     a12, a11");
    print_qacc(0);
    asm volatile("  movi    a11, -16");
    asm volatile("   ee.ldqa.s8.128.xp     a12, a11");
    print_qacc(1);
    asm volatile("  movi    a11, 16");
    asm volatile("   ee.ldqa.u16.128.xp     a12, a11");
    print_qacc(2);
    asm volatile("  movi    a11, -16");
    asm volatile("   ee.ldqa.s16.128.xp     a12, a11");
    print_qacc(3);
}

void test_translate_vldbc_s3(unsigned int a2, unsigned int a3, unsigned int a4, unsigned int a5, unsigned int a6)
{
    uint8_t* ptr_s8x = (uint8_t*)data_x;

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("   ee.vldbc.8.ip     q0, a12, 1");
    asm volatile("   ee.vldbc.8.ip     q1, a12, 1");
    asm volatile("   ee.vldbc.8.ip     q2, a12, 1");
    asm volatile("   ee.vldbc.8.ip     q3, a12, 1");
    asm volatile("   ee.vldbc.8.ip     q4, a12, 1");
    asm volatile("   ee.vldbc.8.ip     q5, a12, 1");
    asm volatile("   ee.vldbc.8.ip     q6, a12, 1");
    asm volatile("   ee.vldbc.8.ip     q7, a12, 1");
    printf("ee.vldbc.8.ip pass\n");
    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("   ee.vldbc.16.ip     q0, a12, 2");
    asm volatile("   ee.vldbc.16.ip     q1, a12, 2");
    asm volatile("   ee.vldbc.16.ip     q2, a12, 2");
    asm volatile("   ee.vldbc.16.ip     q3, a12, 2");
    asm volatile("   ee.vldbc.16.ip     q4, a12, 2");
    asm volatile("   ee.vldbc.16.ip     q5, a12, 2");
    asm volatile("   ee.vldbc.16.ip     q6, a12, 2");
    asm volatile("   ee.vldbc.16.ip     q7, a12, 2");
    printf("ee.vldbc.16.ip pass\n");
    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("   ee.vldbc.32.ip     q0, a12, 4");
    asm volatile("   ee.vldbc.32.ip     q1, a12, 4");
    asm volatile("   ee.vldbc.32.ip     q2, a12, 4");
    asm volatile("   ee.vldbc.32.ip     q3, a12, 4");
    asm volatile("   ee.vldbc.32.ip     q4, a12, 4");
    asm volatile("   ee.vldbc.32.ip     q5, a12, 4");
    asm volatile("   ee.vldbc.32.ip     q6, a12, 4");
    asm volatile("   ee.vldbc.32.ip     q7, a12, 4");
    printf("ee.vldbc.32.ip pass\n");
    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("  movi    a11, 1");
    asm volatile("   ee.vldbc.8.xp     q0, a12, a11");
    asm volatile("   ee.vldbc.8.xp     q1, a12, a11");
    asm volatile("   ee.vldbc.8.xp     q2, a12, a11");
    asm volatile("   ee.vldbc.8.xp     q3, a12, a11");
    asm volatile("   ee.vldbc.8.xp     q4, a12, a11");
    asm volatile("   ee.vldbc.8.xp     q5, a12, a11");
    asm volatile("   ee.vldbc.8.xp     q6, a12, a11");
    asm volatile("   ee.vldbc.8.xp     q7, a12, a11");
    printf("ee.vldbc.8.xp pass\n");
    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("  movi    a11, 2");
    asm volatile("   ee.vldbc.16.xp     q0, a12, a11");
    asm volatile("   ee.vldbc.16.xp     q1, a12, a11");
    asm volatile("   ee.vldbc.16.xp     q2, a12, a11");
    asm volatile("   ee.vldbc.16.xp     q3, a12, a11");
    asm volatile("   ee.vldbc.16.xp     q4, a12, a11");
    asm volatile("   ee.vldbc.16.xp     q5, a12, a11");
    asm volatile("   ee.vldbc.16.xp     q6, a12, a11");
    asm volatile("   ee.vldbc.16.xp     q7, a12, a11");
    printf("ee.vldbc.16.ip pass\n");
    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("  movi    a11, 4");
    asm volatile("   ee.vldbc.32.xp     q0, a12, a11");
    asm volatile("   ee.vldbc.32.xp     q1, a12, a11");
    asm volatile("   ee.vldbc.32.xp     q2, a12, a11");
    asm volatile("   ee.vldbc.32.xp     q3, a12, a11");
    asm volatile("   ee.vldbc.32.xp     q4, a12, a11");
    asm volatile("   ee.vldbc.32.xp     q5, a12, a11");
    asm volatile("   ee.vldbc.32.xp     q6, a12, a11");
    asm volatile("   ee.vldbc.32.xp     q7, a12, a11");
    printf("ee.vldbc.32.ip pass\n");
    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("   ee.vldhbc.16.incp     q0, q1, a12");
    asm volatile("   ee.vldhbc.16.incp     q2, q3, a12");
    asm volatile("   ee.vldhbc.16.incp     q4, q5, a12");
    asm volatile("   ee.vldhbc.16.incp     q6, q7, a12");
    printf("ee.vldhbc.16.incp pass\n");
}

void test_translate_vst_64_s3(unsigned int a2, unsigned int a3, unsigned int a4, unsigned int a5, unsigned int a6)
{
    for (int i = 0 ; i < 8 ; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    uint8_t* ptr_s8z = (uint8_t*)data_z;

    // Load initial pointer
    asm volatile("  mov     a12, %0" :: "a"(ptr_s8z));

    asm volatile("  ee.vst.l.64.ip     q0, a12, 8");
    asm volatile("  ee.vst.h.64.ip     q0, a12, 8");
    asm volatile("  ee.vst.l.64.ip     q1, a12, 8");
    asm volatile("  ee.vst.h.64.ip     q1, a12, 8");
    asm volatile("  ee.vst.l.64.ip     q2, a12, 8");
    asm volatile("  ee.vst.h.64.ip     q2, a12, 8");
    asm volatile("  ee.vst.l.64.ip     q3, a12, 8");
    asm volatile("  ee.vst.h.64.ip     q3, a12, 8");
    asm volatile("  ee.vst.l.64.ip     q4, a12, 8");
    asm volatile("  ee.vst.h.64.ip     q4, a12, 8");
    asm volatile("  ee.vst.l.64.ip     q5, a12, 8");
    asm volatile("  ee.vst.h.64.ip     q5, a12, 8");
    asm volatile("  ee.vst.l.64.ip     q6, a12, 8");
    asm volatile("  ee.vst.h.64.ip     q6, a12, 8");
    asm volatile("  ee.vst.l.64.ip     q7, a12, 8");
    asm volatile("  ee.vst.h.64.ip     q7, a12, 8");

    for (int i = 0 ; i < 8 ; i++) {
        write_q_reg(i, &data_x[i * 16 + 8 * 16]);
    }

    asm volatile("  movi    a11, 8");
    asm volatile("  ee.vst.l.64.xp     q0, a12, a11");
    asm volatile("  ee.vst.h.64.xp     q0, a12, a11");
    asm volatile("  ee.vst.l.64.xp     q1, a12, a11");
    asm volatile("  ee.vst.h.64.xp     q1, a12, a11");
    asm volatile("  ee.vst.l.64.xp     q2, a12, a11");
    asm volatile("  ee.vst.h.64.xp     q2, a12, a11");
    asm volatile("  ee.vst.l.64.xp     q3, a12, a11");
    asm volatile("  ee.vst.h.64.xp     q3, a12, a11");
    asm volatile("  ee.vst.l.64.xp     q4, a12, a11");
    asm volatile("  ee.vst.h.64.xp     q4, a12, a11");
    asm volatile("  ee.vst.l.64.xp     q5, a12, a11");
    asm volatile("  ee.vst.h.64.xp     q5, a12, a11");
    asm volatile("  ee.vst.l.64.xp     q6, a12, a11");
    asm volatile("  ee.vst.h.64.xp     q6, a12, a11");
    asm volatile("  ee.vst.l.64.xp     q7, a12, a11");
    asm volatile("  ee.vst.h.64.xp     q7, a12, a11");

    int errors = 0;
    for (int i = 0; i < 16 * 16; i++) {
        if (ptr_s8z[i] != data_x[i]) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i], data_x[i], __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vst.[l/h].64.[ip/xp] has %i errors\n", errors);
}

void test_translate_ldf_128_ip(unsigned int a2, unsigned int a3, unsigned int a4, unsigned int a5, unsigned int a6)
{
    float* src_ptr = (float*) data_x;
    float* dest_ptr = (float*) data_z;
    for (int i = 0; i < 256; i++) {
        src_ptr[i] = i + 1;
    }

    asm volatile("  mov     a12, %0" :: "a"(src_ptr));
    asm volatile("  mov     a10, %0" :: "a"(dest_ptr));

    asm volatile("  ee.ldf.128.ip     f3, f2, f1, f0, a12, 16");
    asm volatile("     ssip f0, a10, 4");
    asm volatile("     ssip f1, a10, 4");
    asm volatile("     ssip f2, a10, 4");
    asm volatile("     ssip f3, a10, 4");

    asm volatile("  ee.ldf.128.ip     f7, f6, f5, f4, a12, 16");
    asm volatile("     ssip f4, a10, 4");
    asm volatile("     ssip f5, a10, 4");
    asm volatile("     ssip f6, a10, 4");
    asm volatile("     ssip f7, a10, 4");

    asm volatile("  ee.ldf.128.ip     f11, f10, f9, f8, a12, 16");
    asm volatile("     ssip f8, a10, 4");
    asm volatile("     ssip f9, a10, 4");
    asm volatile("     ssip f10, a10, 4");
    asm volatile("     ssip f11, a10, 4");

    asm volatile("  ee.ldf.128.ip     f15, f14, f13, f12, a12, 16");
    asm volatile("     ssip f12, a10, 4");
    asm volatile("     ssip f13, a10, 4");
    asm volatile("     ssip f14, a10, 4");
    asm volatile("     ssip f15, a10, 4");

    asm volatile("  ee.ldf.128.ip     f3, f2, f1, f0, a12, 16");
    asm volatile("  ee.ldf.128.ip     f7, f6, f5, f4, a12, 16");
    asm volatile("  ee.ldf.128.ip     f11, f10, f9, f8, a12, 16");
    asm volatile("  ee.ldf.128.ip     f15, f14, f13, f12, a12, 16");

    asm volatile("  ee.stf.128.ip     f3, f2, f1, f0, a10, 16");
    asm volatile("  ee.stf.128.ip     f7, f6, f5, f4, a10, 16");
    asm volatile("  ee.stf.128.ip     f11, f10, f9, f8, a10, 16");
    asm volatile("  ee.stf.128.ip     f15, f14, f13, f12, a10, 16");

    asm volatile("  movi    a11, 16");
    asm volatile("  ee.ldf.128.xp     f3, f2, f1, f0, a12, a11");
    asm volatile("     ssip f0, a10, 4");
    asm volatile("     ssip f1, a10, 4");
    asm volatile("     ssip f2, a10, 4");
    asm volatile("     ssip f3, a10, 4");

    asm volatile("  ee.ldf.128.xp     f7, f6, f5, f4, a12, a11");
    asm volatile("     ssip f4, a10, 4");
    asm volatile("     ssip f5, a10, 4");
    asm volatile("     ssip f6, a10, 4");
    asm volatile("     ssip f7, a10, 4");

    asm volatile("  ee.ldf.128.xp     f11, f10, f9, f8, a12, a11");
    asm volatile("     ssip f8, a10, 4");
    asm volatile("     ssip f9, a10, 4");
    asm volatile("     ssip f10, a10, 4");
    asm volatile("     ssip f11, a10, 4");

    asm volatile("  ee.ldf.128.xp     f15, f14, f13, f12, a12, a11");
    asm volatile("     ssip f12, a10, 4");
    asm volatile("     ssip f13, a10, 4");
    asm volatile("     ssip f14, a10, 4");
    asm volatile("     ssip f15, a10, 4");

    asm volatile("  ee.ldf.128.xp     f3, f2, f1, f0, a12, a11");
    asm volatile("  ee.ldf.128.xp     f7, f6, f5, f4, a12, a11");
    asm volatile("  ee.ldf.128.xp     f11, f10, f9, f8, a12, a11");
    asm volatile("  ee.ldf.128.xp     f15, f14, f13, f12, a12, a11");

    asm volatile("  ee.stf.128.xp     f3, f2, f1, f0, a10, a11");
    asm volatile("  ee.stf.128.xp     f7, f6, f5, f4, a10, a11");
    asm volatile("  ee.stf.128.xp     f11, f10, f9, f8, a10, a11");
    asm volatile("  ee.stf.128.xp     f15, f14, f13, f12, a10, a11");

    asm volatile("  ee.ldf.64.ip     f1, f0, a12, 8");
    asm volatile("     ssip f0, a10, 4");
    asm volatile("     ssip f1, a10, 4");
    asm volatile("  ee.ldf.64.ip     f3, f2, a12, 8");
    asm volatile("     ssip f2, a10, 4");
    asm volatile("     ssip f3, a10, 4");
    asm volatile("  ee.ldf.64.ip     f5, f4, a12, 8");
    asm volatile("     ssip f4, a10, 4");
    asm volatile("     ssip f5, a10, 4");
    asm volatile("  ee.ldf.64.ip     f7, f6, a12, 8");
    asm volatile("     ssip f6, a10, 4");
    asm volatile("     ssip f7, a10, 4");
    asm volatile("  ee.ldf.64.ip     f9, f8, a12, 8");
    asm volatile("     ssip f8, a10, 4");
    asm volatile("     ssip f9, a10, 4");
    asm volatile("  ee.ldf.64.ip     f11, f10, a12, 8");
    asm volatile("     ssip f10, a10, 4");
    asm volatile("     ssip f11, a10, 4");
    asm volatile("  ee.ldf.64.ip     f13, f12, a12, 8");
    asm volatile("     ssip f12, a10, 4");
    asm volatile("     ssip f13, a10, 4");
    asm volatile("  ee.ldf.64.ip     f15, f14, a12, 8");
    asm volatile("     ssip f14, a10, 4");
    asm volatile("     ssip f15, a10, 4");

    asm volatile("  ee.ldf.64.ip     f1, f0, a12, 8");
    asm volatile("  ee.ldf.64.ip     f3, f2, a12, 8");
    asm volatile("  ee.ldf.64.ip     f5, f4, a12, 8");
    asm volatile("  ee.ldf.64.ip     f7, f6, a12, 8");
    asm volatile("  ee.ldf.64.ip     f9, f8, a12, 8");
    asm volatile("  ee.ldf.64.ip     f11, f10, a12, 8");
    asm volatile("  ee.ldf.64.ip     f13, f12, a12, 8");
    asm volatile("  ee.ldf.64.ip     f15, f14, a12, 8");

    asm volatile("  ee.stf.64.ip     f1, f0, a10, 8");
    asm volatile("  ee.stf.64.ip     f3, f2, a10, 8");
    asm volatile("  ee.stf.64.ip     f5, f4, a10, 8");
    asm volatile("  ee.stf.64.ip     f7, f6, a10, 8");
    asm volatile("  ee.stf.64.ip     f9, f8, a10, 8");
    asm volatile("  ee.stf.64.ip     f11, f10, a10, 8");
    asm volatile("  ee.stf.64.ip     f13, f12, a10, 8");
    asm volatile("  ee.stf.64.ip     f15, f14, a10, 8");

    asm volatile("  movi    a11, 8");
    asm volatile("  ee.ldf.64.xp     f1, f0, a12, a11");
    asm volatile("     ssip f0, a10, 4");
    asm volatile("     ssip f1, a10, 4");
    asm volatile("  ee.ldf.64.xp     f3, f2, a12, a11");
    asm volatile("     ssip f2, a10, 4");
    asm volatile("     ssip f3, a10, 4");
    asm volatile("  ee.ldf.64.xp     f5, f4, a12, a11");
    asm volatile("     ssip f4, a10, 4");
    asm volatile("     ssip f5, a10, 4");
    asm volatile("  ee.ldf.64.xp     f7, f6, a12, a11");
    asm volatile("     ssip f6, a10, 4");
    asm volatile("     ssip f7, a10, 4");
    asm volatile("  ee.ldf.64.xp     f9, f8, a12, a11");
    asm volatile("     ssip f8, a10, 4");
    asm volatile("     ssip f9, a10, 4");
    asm volatile("  ee.ldf.64.xp     f11, f10, a12, a11");
    asm volatile("     ssip f10, a10, 4");
    asm volatile("     ssip f11, a10, 4");
    asm volatile("  ee.ldf.64.xp     f13, f12, a12, a11");
    asm volatile("     ssip f12, a10, 4");
    asm volatile("     ssip f13, a10, 4");
    asm volatile("  ee.ldf.64.xp     f15, f14, a12, a11");
    asm volatile("     ssip f14, a10, 4");
    asm volatile("     ssip f15, a10, 4");

    asm volatile("  ee.ldf.64.xp     f1, f0, a12, a11");
    asm volatile("  ee.ldf.64.xp     f3, f2, a12, a11");
    asm volatile("  ee.ldf.64.xp     f5, f4, a12, a11");
    asm volatile("  ee.ldf.64.xp     f7, f6, a12, a11");
    asm volatile("  ee.ldf.64.xp     f9, f8, a12, a11");
    asm volatile("  ee.ldf.64.xp     f11, f10, a12, a11");
    asm volatile("  ee.ldf.64.xp     f13, f12, a12, a11");
    asm volatile("  ee.ldf.64.xp     f15, f14, a12, a11");

    asm volatile("  ee.stf.64.xp     f1, f0, a10, a11");
    asm volatile("  ee.stf.64.xp     f3, f2, a10, a11");
    asm volatile("  ee.stf.64.xp     f5, f4, a10, a11");
    asm volatile("  ee.stf.64.xp     f7, f6, a10, a11");
    asm volatile("  ee.stf.64.xp     f9, f8, a10, a11");
    asm volatile("  ee.stf.64.xp     f11, f10, a10, a11");
    asm volatile("  ee.stf.64.xp     f13, f12, a10, a11");
    asm volatile("  ee.stf.64.xp     f15, f14, a10, a11");

    int errors = 0;
    for (int i = 0; i < 8 * 16; i++) {
        if (src_ptr[i] != dest_ptr[i]) {
            printf("error at %i value %f expected %f in line: %i, in file %s\n", i, dest_ptr[i], src_ptr[i], __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.[ldf/stf].[128/64].[ip/xp] has %i errors\n", errors);
}

void test_translate_zero(unsigned int a2, unsigned int a3, unsigned int a4, unsigned int a5, unsigned int a6)
{
    for (int i = 0; i < 1024; i++) {
        data_x[i] = -1;
        data_y[i] = i;
    }

    write_accx_reg(data_x);
    write_qacc_reg(data_x);
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, data_x);
    }
    asm volatile("  ee.zero.qacc");
    asm volatile("  ee.zero.accx");
    asm volatile("  ee.zero.q q0");
    asm volatile("  ee.zero.q q1");
    asm volatile("  ee.zero.q q2");
    asm volatile("  ee.zero.q q3");
    asm volatile("  ee.zero.q q4");
    asm volatile("  ee.zero.q q5");
    asm volatile("  ee.zero.q q6");
    asm volatile("  ee.zero.q q7");

    read_accx_reg(&data_z[0]);
    read_qacc_reg(&data_z[8]);
    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_z[(8 + 40) + 16 * i]);
    }
    int errors = 0;
    for (int i = 0; i < (48 + 16 * 8); i++) {
        if (data_z[i] != 0) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, data_z[i], 0, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("test_translate_zero has %i errors\n", errors);
}

void translate_wrur(unsigned int a2, unsigned int a3, unsigned int a4, unsigned int a5, unsigned int a6)
{
    unsigned int* ptr_s32x = (unsigned int*)data_x;
    unsigned int* ptr_s32z = (unsigned int*)data_z;
    for (int i = 0; i < 256; i++) {
        ptr_s32x[i] = i + 1;
    }

    asm volatile("  mov     a12, %0" :: "a"(ptr_s32x));
    asm volatile("  mov     a13, %0" :: "a"(ptr_s32z));

    asm("   l32i     a4, a12, 0");
    asm("   wur      a4, gpio_out");
    asm("   l32i     a4, a12, 4");
    asm("   wur      a4, sar_byte");
    asm("   l32i     a4, a12, 8");
    asm("   wur      a4, fft_bit_width");
    asm("   l32i     a4, a12, 12");
    asm("   wur      a4, ua_state_0");
    asm("   l32i     a4, a12, 16");
    asm("   wur      a4, ua_state_1");
    asm("   l32i     a4, a12, 20");
    asm("   wur      a4, ua_state_2");
    asm("   l32i     a4, a12, 24");
    asm("   wur      a4, ua_state_3");

    asm("   rur     a4, gpio_out");
    asm("   S32I    a4, a13, 0");
    asm("   rur     a4, sar_byte");
    asm("   S32I    a4, a13, 4");
    asm("   rur     a4, fft_bit_width");
    asm("   S32I    a4, a13, 8");
    asm("   rur     a4, ua_state_0");
    asm("   S32I    a4, a13, 12");
    asm("   rur     a4, ua_state_1");
    asm("   S32I    a4, a13, 16");
    asm("   rur     a4, ua_state_2");
    asm("   S32I    a4, a13, 20");
    asm("   rur     a4, ua_state_3");
    asm("   S32I    a4, a13, 24");

    int errors = 0;
    for (int i = 0; i < 7; i++) {
        if (ptr_s32z[i] != ptr_s32x[i]) {
            printf("error at %i value %8.8x expected %8.8x in line: %i, in file %s\n", i, ptr_s32z[i], ptr_s32x[i], __LINE__, __FILE__);
            errors++;
        }
    }
    printf("translate_wrur has %i errors\n", errors);

}

void test_translate_mov_qacc_s3(unsigned int a2, unsigned int a3, unsigned int a4, unsigned int a5, unsigned int a6)
{
    for (int i = 0; i < 1024; i++) {
        data_x[i] = i + 1;
        data_y[i] = i;
    }

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u8.qacc   q0");
    print_qacc(0);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u8.qacc   q1");
    print_qacc(0);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u8.qacc   q2");
    print_qacc(0);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u8.qacc   q3");
    print_qacc(0);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u8.qacc   q4");
    print_qacc(0);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u8.qacc   q5");
    print_qacc(0);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u8.qacc   q6");
    print_qacc(0);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u8.qacc   q7");
    print_qacc(0);

    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s8.qacc   q0");
    print_qacc(1);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s8.qacc   q1");
    print_qacc(1);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s8.qacc   q2");
    print_qacc(1);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s8.qacc   q3");
    print_qacc(1);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s8.qacc   q4");
    print_qacc(1);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s8.qacc   q5");
    print_qacc(1);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s8.qacc   q6");
    print_qacc(1);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s8.qacc   q7");
    print_qacc(1);

    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u16.qacc   q0");
    print_qacc(2);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u16.qacc   q1");
    print_qacc(2);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u16.qacc   q2");
    print_qacc(2);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u16.qacc   q3");
    print_qacc(2);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u16.qacc   q4");
    print_qacc(2);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u16.qacc   q5");
    print_qacc(2);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u16.qacc   q6");
    print_qacc(2);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.u16.qacc   q7");
    print_qacc(2);

    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s16.qacc   q0");
    print_qacc(3);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s16.qacc   q1");
    print_qacc(3);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s16.qacc   q2");
    print_qacc(3);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s16.qacc   q3");
    print_qacc(3);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s16.qacc   q4");
    print_qacc(3);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s16.qacc   q5");
    print_qacc(3);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s16.qacc   q6");
    print_qacc(3);
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.mov.s16.qacc   q7");
    print_qacc(3);

}

void translate_movi_a_s3(unsigned int a2, unsigned int a3, unsigned int a4, unsigned int a5, unsigned int a6)
{
    for (int i = 0; i < 1024; i++) {
        data_x[i] = i + 1;
        data_y[i] = i + 2;
    }
    uint8_t* ptr_s8z = (uint8_t*)data_z;

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm volatile("  mov     a12, %0" :: "a"(ptr_s8z));

    asm volatile("   ee.movi.32.a     q0, a12, 0");
    asm volatile("   S32I    a12, a2, 0");
    asm volatile("   ee.movi.32.a     q0, a12, 1");
    asm volatile("   S32I    a12, a2, 4");
    asm volatile("   ee.movi.32.a     q0, a12, 2");
    asm volatile("   S32I    a12, a2, 8");
    asm volatile("   ee.movi.32.a     q0, a12, 3");
    asm volatile("   S32I    a12, a2, 12");

    asm volatile("   ee.movi.32.a     q1, a12, 0");
    asm volatile("   S32I    a12, a2, 16");
    asm volatile("   ee.movi.32.a     q1, a12, 1");
    asm volatile("   S32I    a12, a2, 20");
    asm volatile("   ee.movi.32.a     q1, a12, 2");
    asm volatile("   S32I    a12, a2, 24");
    asm volatile("   ee.movi.32.a     q1, a12, 3");
    asm volatile("   S32I    a12, a2, 28");

    asm volatile("   ee.movi.32.a     q2, a12, 0");
    asm volatile("   S32I    a12, a2, 32");
    asm volatile("   ee.movi.32.a     q2, a12, 1");
    asm volatile("   S32I    a12, a2, 36");
    asm volatile("   ee.movi.32.a     q2, a12, 2");
    asm volatile("   S32I    a12, a2, 40");
    asm volatile("   ee.movi.32.a     q2, a12, 3");
    asm volatile("   S32I    a12, a2, 44");

    asm volatile("   ee.movi.32.a     q3, a12, 0");
    asm volatile("   S32I    a12, a2, 48");
    asm volatile("   ee.movi.32.a     q3, a12, 1");
    asm volatile("   S32I    a12, a2, 52");
    asm volatile("   ee.movi.32.a     q3, a12, 2");
    asm volatile("   S32I    a12, a2, 56");
    asm volatile("   ee.movi.32.a     q3, a12, 3");
    asm volatile("   S32I    a12, a2, 60");

    asm volatile("   ee.movi.32.a     q4, a12, 0");
    asm volatile("   S32I    a12, a2, 64");
    asm volatile("   ee.movi.32.a     q4, a12, 1");
    asm volatile("   S32I    a12, a2, 68");
    asm volatile("   ee.movi.32.a     q4, a12, 2");
    asm volatile("   S32I    a12, a2, 72");
    asm volatile("   ee.movi.32.a     q4, a12, 3");
    asm volatile("   S32I    a12, a2, 76");

    asm volatile("   ee.movi.32.a     q5, a12, 0");
    asm volatile("   S32I    a12, a2, 80");
    asm volatile("   ee.movi.32.a     q5, a12, 1");
    asm volatile("   S32I    a12, a2, 84");
    asm volatile("   ee.movi.32.a     q5, a12, 2");
    asm volatile("   S32I    a12, a2, 88");
    asm volatile("   ee.movi.32.a     q5, a12, 3");
    asm volatile("   S32I    a12, a2, 92");

    asm volatile("   ee.movi.32.a     q6, a12, 0");
    asm volatile("   S32I    a12, a2, 96");
    asm volatile("   ee.movi.32.a     q6, a12, 1");
    asm volatile("   S32I    a12, a2, 100");
    asm volatile("   ee.movi.32.a     q6, a12, 2");
    asm volatile("   S32I    a12, a2, 104");
    asm volatile("   ee.movi.32.a     q6, a12, 3");
    asm volatile("   S32I    a12, a2, 108");

    asm volatile("   ee.movi.32.a     q7, a12, 0");
    asm volatile("   S32I    a12, a2, 112");
    asm volatile("   ee.movi.32.a     q7, a12, 1");
    asm volatile("   S32I    a12, a2, 116");
    asm volatile("   ee.movi.32.a     q7, a12, 2");
    asm volatile("   S32I    a12, a2, 120");
    asm volatile("   ee.movi.32.a     q7, a12, 3");
    asm volatile("   S32I    a12, a2, 124");

    int errors = 0;
    for (int i = 0; i < 8 * 16; i++) {
        if (data_z[i] != data_x[i]) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, data_z[i], data_x[i], __LINE__, __FILE__);
            errors++;
        }
    }
    printf("translate_movi_s3 ee.movi.32.a has %i errors\n", errors);

}

void translate_movi_q_s3(unsigned int a2, unsigned int a3, unsigned int a4, unsigned int a5, unsigned int a6)
{
    for (int i = 0; i < 1024; i++) {
        data_x[i] = i + 1;
        data_y[i] = i + 2;
    }
    uint8_t* ptr_s8y = (uint8_t*)data_y;

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8y));

    asm("   l32i     a4, a12, 0");
    asm volatile("   ee.movi.32.q     q0, a4, 0");
    asm("   l32i     a4, a12, 4");
    asm volatile("   ee.movi.32.q     q0, a4, 1");
    asm("   l32i     a4, a12, 8");
    asm volatile("   ee.movi.32.q     q0, a4, 2");
    asm("   l32i     a4, a12, 12");
    asm volatile("   ee.movi.32.q     q0, a4, 3");

    asm("   l32i     a4, a12, 16");
    asm volatile("   ee.movi.32.q     q1, a4, 0");
    asm("   l32i     a4, a12, 20");
    asm volatile("   ee.movi.32.q     q1, a4, 1");
    asm("   l32i     a4, a12, 24");
    asm volatile("   ee.movi.32.q     q1, a4, 2");
    asm("   l32i     a4, a12, 28");
    asm volatile("   ee.movi.32.q     q1, a4, 3");

    asm("   l32i     a4, a12, 32");
    asm volatile("   ee.movi.32.q     q2, a4, 0");
    asm("   l32i     a4, a12, 36");
    asm volatile("   ee.movi.32.q     q2, a4, 1");
    asm("   l32i     a4, a12, 40");
    asm volatile("   ee.movi.32.q     q2, a4, 2");
    asm("   l32i     a4, a12, 44");
    asm volatile("   ee.movi.32.q     q2, a4, 3");

    asm("   l32i     a4, a12, 48");
    asm volatile("   ee.movi.32.q     q3, a4, 0");
    asm("   l32i     a4, a12, 52");
    asm volatile("   ee.movi.32.q     q3, a4, 1");
    asm("   l32i     a4, a12, 56");
    asm volatile("   ee.movi.32.q     q3, a4, 2");
    asm("   l32i     a4, a12, 60");
    asm volatile("   ee.movi.32.q     q3, a4, 3");

    asm("   l32i     a4, a12, 64");
    asm volatile("   ee.movi.32.q     q4, a4, 0");
    asm("   l32i     a4, a12, 68");
    asm volatile("   ee.movi.32.q     q4, a4, 1");
    asm("   l32i     a4, a12, 72");
    asm volatile("   ee.movi.32.q     q4, a4, 2");
    asm("   l32i     a4, a12, 76");
    asm volatile("   ee.movi.32.q     q4, a4, 3");

    asm("   l32i     a4, a12, 80");
    asm volatile("   ee.movi.32.q     q5, a4, 0");
    asm("   l32i     a4, a12, 84");
    asm volatile("   ee.movi.32.q     q5, a4, 1");
    asm("   l32i     a4, a12, 88");
    asm volatile("   ee.movi.32.q     q5, a4, 2");
    asm("   l32i     a4, a12, 92");
    asm volatile("   ee.movi.32.q     q5, a4, 3");

    asm("   l32i     a4, a12, 96");
    asm volatile("   ee.movi.32.q     q6, a4, 0");
    asm("   l32i     a4, a12, 100");
    asm volatile("   ee.movi.32.q     q6, a4, 1");
    asm("   l32i     a4, a12, 104");
    asm volatile("   ee.movi.32.q     q6, a4, 2");
    asm("   l32i     a4, a12, 108");
    asm volatile("   ee.movi.32.q     q6, a4, 3");

    asm("   l32i     a4, a12, 112");
    asm volatile("   ee.movi.32.q     q7, a4, 0");
    asm("   l32i     a4, a12, 116");
    asm volatile("   ee.movi.32.q     q7, a4, 1");
    asm("   l32i     a4, a12, 120");
    asm volatile("   ee.movi.32.q     q7, a4, 2");
    asm("   l32i     a4, a12, 124");
    asm volatile("   ee.movi.32.q     q7, a4, 3");

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_z[i * 16]);
    }

    int errors = 0;
    for (int i = 0; i < 8 * 16; i++) {
        if (data_y[i] != data_z[i]) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, data_z[i], data_y[i], __LINE__, __FILE__);
            errors++;
        }
    }
    printf("translate_movi_s3 ee.movi.32.q has %i errors\n", errors);
}

void test_translate_zip_s3(unsigned int a2, unsigned int a3, unsigned int a4, unsigned int a5, unsigned int a6)
{
    for (int i = 0; i < 1024; i++) {
        data_x[i] = i + 1;
        data_y[i] = i + 2;
        data_z[i] = i + 3;
    }

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm volatile("   ee.vzip.8     q0, q1");
    asm volatile("   ee.vzip.8     q2, q3");
    asm volatile("   ee.vzip.8     q4, q5");
    asm volatile("   ee.vzip.8     q6, q7");

    asm volatile("   ee.vunzip.8     q0, q1");
    asm volatile("   ee.vunzip.8     q2, q3");
    asm volatile("   ee.vunzip.8     q4, q5");
    asm volatile("   ee.vunzip.8     q6, q7");

    asm volatile("   ee.vzip.16     q0, q1");
    asm volatile("   ee.vzip.16     q2, q3");
    asm volatile("   ee.vzip.16     q4, q5");
    asm volatile("   ee.vzip.16     q6, q7");

    asm volatile("   ee.vunzip.16     q0, q1");
    asm volatile("   ee.vunzip.16     q2, q3");
    asm volatile("   ee.vunzip.16     q4, q5");
    asm volatile("   ee.vunzip.16     q6, q7");

    asm volatile("   ee.vzip.32     q0, q1");
    asm volatile("   ee.vzip.32     q2, q3");
    asm volatile("   ee.vzip.32     q4, q5");
    asm volatile("   ee.vzip.32     q6, q7");

    asm volatile("   ee.vunzip.32     q0, q1");
    asm volatile("   ee.vunzip.32     q2, q3");
    asm volatile("   ee.vunzip.32     q4, q5");
    asm volatile("   ee.vunzip.32     q6, q7");

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_z[i * 16]);
    }

    int errors = 0;
    for (int i = 0; i < 8 * 16; i++) {
        if (data_x[i] != data_z[i]) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, data_z[i], data_x[i], __LINE__, __FILE__);
            errors++;
        }
    }
    printf("vzip/vunzip  has %i errors\n", errors);
}

void test_translate_vadds_s8_s3()
{
    for (int i = 0; i < 1024; i++) {
        data_x[i] = 1;
        data_y[i] = 1;
        data_z[i] = 1;
    }
    int8_t* ptr_s8y = (int8_t*)data_y;
    int8_t* ptr_s8z = (int8_t*)data_z;
    for (int i = 0; i < 8; i++) {
        int k0 = i % 8;
        int k1 = (i + 1) % 8;
        int k2 = (i + 2) % 8;
        ptr_s8y[k2] = ptr_s8y[k1] + ptr_s8y[k0];
    }

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm volatile("   ee.vadds.s8     q2, q1, q0");
    asm volatile("   ee.vadds.s8     q3, q2, q1");
    asm volatile("   ee.vadds.s8     q4, q3, q2");
    asm volatile("   ee.vadds.s8     q5, q4, q3");
    asm volatile("   ee.vadds.s8     q6, q5, q4");
    asm volatile("   ee.vadds.s8     q7, q6, q5");
    asm volatile("   ee.vadds.s8     q0, q7, q6");
    asm volatile("   ee.vadds.s8     q1, q0, q7");

    int errors = 0;
    for (int i = 0; i < 8; i++) {
        // print_qn(i);
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 16; k++) {
            if (ptr_s8y[i] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8y[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vadds.s8 has %i errors\n", errors);
}

void test_translate_vadds_s16_s3()
{
    for (int i = 0; i < 512; i++) {
        data_x[i * 2] = 1;
        data_y[i * 2] = 1;
        data_z[i * 2] = 0;
        data_x[i * 2 + 1] = 0;
        data_y[i * 2 + 1] = 0;
        data_z[i * 2 + 1] = 0;
    }
    int16_t* ptr_s16y = (int16_t*)data_y;
    int16_t* ptr_s16z = (int16_t*)data_z;
    for (int i = 0; i < 8; i++) {
        int k0 = i % 8;
        int k1 = (i + 1) % 8;
        int k2 = (i + 2) % 8;
        ptr_s16y[k2] = ptr_s16y[k1] + ptr_s16y[k0];
    }

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm volatile("   ee.vadds.s16     q2, q1, q0");
    asm volatile("   ee.vadds.s16     q3, q2, q1");
    asm volatile("   ee.vadds.s16     q4, q3, q2");
    asm volatile("   ee.vadds.s16     q5, q4, q3");
    asm volatile("   ee.vadds.s16     q6, q5, q4");
    asm volatile("   ee.vadds.s16     q7, q6, q5");
    asm volatile("   ee.vadds.s16     q0, q7, q6");
    asm volatile("   ee.vadds.s16     q1, q0, q7");

    int errors = 0;
    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 8; k++) {
            if (ptr_s16y[i] != ptr_s16z[i * 8 + k]) {
                printf("error at %i value %4.4x expected %4.4x in line: %i, in file %s\n", i, ptr_s16z[i * 16 + k], ptr_s16y[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vadds.s16 has %i errors\n", errors);
}

void test_translate_vadds_s32_s3()
{
    for (int i = 0; i < 512; i++) {
        data_x[i * 2] = 1;
        data_y[i * 2] = 1;
        data_z[i * 2] = 0;
        data_x[i * 2 + 1] = 0;
        data_y[i * 2 + 1] = 0;
        data_z[i * 2 + 1] = 0;
    }
    int16_t* ptr_s16y = (int16_t*)data_y;
    int16_t* ptr_s16z = (int16_t*)data_z;
    for (int i = 0; i < 8; i++) {
        int k0 = i % 8;
        int k1 = (i + 1) % 8;
        int k2 = (i + 2) % 8;
        ptr_s16y[k2] = ptr_s16y[k1] + ptr_s16y[k0];
    }

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm volatile("   ee.vadds.s32     q2, q1, q0");
    asm volatile("   ee.vadds.s32     q3, q2, q1");
    asm volatile("   ee.vadds.s32     q4, q3, q2");
    asm volatile("   ee.vadds.s32     q5, q4, q3");
    asm volatile("   ee.vadds.s32     q6, q5, q4");
    asm volatile("   ee.vadds.s32     q7, q6, q5");
    asm volatile("   ee.vadds.s32     q0, q7, q6");
    asm volatile("   ee.vadds.s32     q1, q0, q7");

    int errors = 0;
    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 8; k++) {
            if (ptr_s16y[i] != ptr_s16z[i * 8 + k]) {
                printf("error at %i value %4.4x expected %4.4x in line: %i, in file %s\n", i, ptr_s16z[i * 16 + k], ptr_s16y[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vadds.s32 has %i errors\n", errors);
}

void test_translate_vadds_s8_ldincp_s3()
{
    for (int i = 0; i < 1024; i++) {
        data_x[i] = 1;
        data_y[i] = 1;
        data_z[i] = 0;
    }
    int errors = 0;
    int8_t* ptr_s8x = (int8_t*)data_x;
    int8_t* ptr_s8y = (int8_t*)data_y;
    int8_t* ptr_s8z = (int8_t*)data_z;
    for (int i = 0; i < 8; i++) {
        int k0 = i % 8;
        int k1 = (i + 1) % 8;
        int k2 = (i + 2) % 8;
        ptr_s8y[k2] = ptr_s8y[k1] + ptr_s8y[k0];
    }

    for (int i = 0; i < 8; i++) {
        // Cleat all data
        write_q_reg(i, &data_z[i * 16]);
    }
    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("  ee.vld.128.ip     q0, a12, 16");
    asm volatile("  ee.vld.128.ip     q1, a12, 16");

    asm volatile("   ee.vadds.s8.ld.incp     q2, a12, q1, q1, q0");
    asm volatile("   ee.vadds.s8.ld.incp     q3, a12, q1, q2, q1");
    asm volatile("   ee.vadds.s8.ld.incp     q4, a12, q1, q1, q0");
    asm volatile("   ee.vadds.s8.ld.incp     q5, a12, q1, q2, q1");
    asm volatile("   ee.vadds.s8.ld.incp     q6, a12, q1, q1, q0");
    asm volatile("   ee.vadds.s8.ld.incp     q7, a12, q1, q2, q1");

    for (int i = 2; i < 8; i++) {
        // print_qn(i);
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vadds.s8.ld.incp has %i errors\n", errors);

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("  ee.vld.128.ip     q0, a12, 16");
    asm volatile("  ee.vld.128.ip     q1, a12, 16");

    asm volatile("   ee.vadds.s16.ld.incp     q2, a12, q1, q1, q0");
    asm volatile("   ee.vadds.s16.ld.incp     q3, a12, q1, q2, q1");
    asm volatile("   ee.vadds.s16.ld.incp     q4, a12, q1, q1, q0");
    asm volatile("   ee.vadds.s16.ld.incp     q5, a12, q1, q2, q1");
    asm volatile("   ee.vadds.s16.ld.incp     q6, a12, q1, q1, q0");
    asm volatile("   ee.vadds.s16.ld.incp     q7, a12, q1, q2, q1");

    for (int i = 2; i < 8; i++) {
        // print_qn(i);
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vadds.s16.ld.incp has %i errors\n", errors);

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("  ee.vld.128.ip     q0, a12, 16");
    asm volatile("  ee.vld.128.ip     q1, a12, 16");

    asm volatile("   ee.vadds.s32.ld.incp     q2, a12, q1, q1, q0");
    asm volatile("   ee.vadds.s32.ld.incp     q3, a12, q1, q2, q1");
    asm volatile("   ee.vadds.s32.ld.incp     q4, a12, q1, q1, q0");
    asm volatile("   ee.vadds.s32.ld.incp     q5, a12, q1, q2, q1");
    asm volatile("   ee.vadds.s32.ld.incp     q6, a12, q1, q1, q0");
    asm volatile("   ee.vadds.s32.ld.incp     q7, a12, q1, q2, q1");

    for (int i = 2; i < 8; i++) {
        // print_qn(i);
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vadds.s32.ld.incp has %i errors\n", errors);
}

void test_translate_vadds_s8_stincp_s3()
{
    for (int i = 0; i < 1024; i++) {
        data_x[i] = i + 1;
        data_y[i] = 1;
        data_z[i] = 0;
    }
    int errors = 0;
    int8_t* ptr_s8x = (int8_t*)data_x;
    int8_t* ptr_s8z = (int8_t*)data_z;

    for (int i = 0; i < 8; i++) {
        // Cleat all data
        write_q_reg(i, &data_x[i * 16]);
    }
    asm volatile("  mov     a12, %0" :: "a"(ptr_s8z));
    asm volatile("   ee.vadds.s8.st.incp     q0, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s8.st.incp     q1, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s8.st.incp     q2, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s8.st.incp     q3, a12, q0, q2, q1");
    asm volatile("   ee.vadds.s8.st.incp     q4, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s8.st.incp     q5, a12, q0, q2, q1");
    asm volatile("   ee.vadds.s8.st.incp     q6, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s8.st.incp     q7, a12, q0, q2, q1");

    for (int i = 0; i < 8; i++) {
        // print_qn(i);
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i * 16 + k] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i * 16 + k], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vadds.s8.st.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        // Cleat all data
        write_q_reg(i, &data_x[i * 16]);
    }
    asm volatile("  mov     a12, %0" :: "a"(ptr_s8z));
    asm volatile("   ee.vadds.s16.st.incp     q0, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s16.st.incp     q1, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s16.st.incp     q2, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s16.st.incp     q3, a12, q0, q2, q1");
    asm volatile("   ee.vadds.s16.st.incp     q4, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s16.st.incp     q5, a12, q0, q2, q1");
    asm volatile("   ee.vadds.s16.st.incp     q6, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s16.st.incp     q7, a12, q0, q2, q1");

    for (int i = 0; i < 8; i++) {
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i * 16 + k] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i * 16 + k], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vadds.s16.st.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        // Cleat all data
        write_q_reg(i, &data_x[i * 16]);
    }
    asm volatile("  mov     a12, %0" :: "a"(ptr_s8z));
    asm volatile("   ee.vadds.s32.st.incp     q0, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s32.st.incp     q1, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s32.st.incp     q2, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s32.st.incp     q3, a12, q0, q2, q1");
    asm volatile("   ee.vadds.s32.st.incp     q4, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s32.st.incp     q5, a12, q0, q2, q1");
    asm volatile("   ee.vadds.s32.st.incp     q6, a12, q0, q1, q0");
    asm volatile("   ee.vadds.s32.st.incp     q7, a12, q0, q2, q1");

    for (int i = 0; i < 8; i++) {
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i * 16 + k] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i * 16 + k], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vadds.s32.st.incp has %i errors\n", errors);
}

void test_translate_vsubs_s8_s3()
{
    for (int i = 0; i < 1024; i++) {
        data_x[i] = 1;
        data_y[i] = 1;
        data_z[i] = 1;
    }
    uint8_t* ptr_s8z = (uint8_t*)data_z;
    uint8_t test_array_s8[] = {0x00, 0xff, 0x00, 0xff, 0xff, 0x00, 0x01, 0x01};
    int errors = 0;

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm volatile("   ee.vsubs.s8     q2, q1, q0");
    asm volatile("   ee.vsubs.s8     q3, q2, q1");
    asm volatile("   ee.vsubs.s8     q4, q3, q2");
    asm volatile("   ee.vsubs.s8     q5, q4, q3");
    asm volatile("   ee.vsubs.s8     q6, q5, q4");
    asm volatile("   ee.vsubs.s8     q7, q6, q5");
    asm volatile("   ee.vsubs.s8     q0, q7, q6");
    asm volatile("   ee.vsubs.s8     q1, q0, q7");

    for (int i = 0; i < 8; i++) {
        // print_qn(i);
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 16; k++) {
            if (test_array_s8[i] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], test_array_s8[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vsubs.s8 has %i errors\n", errors);

    uint16_t t_test_array_s16[] = {0, 0xfeff, 0x00, 0xfeff, 0xfeff, 0x00, 0x0101, 0x101};
    int16_t* test_array_s16 = (int16_t*)t_test_array_s16;
    int16_t* ptr_s16z = (int16_t*)data_z;
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm volatile("   ee.vsubs.s16     q2, q1, q0");
    asm volatile("   ee.vsubs.s16     q3, q2, q1");
    asm volatile("   ee.vsubs.s16     q4, q3, q2");
    asm volatile("   ee.vsubs.s16     q5, q4, q3");
    asm volatile("   ee.vsubs.s16     q6, q5, q4");
    asm volatile("   ee.vsubs.s16     q7, q6, q5");
    asm volatile("   ee.vsubs.s16     q0, q7, q6");
    asm volatile("   ee.vsubs.s16     q1, q0, q7");

    for (int i = 0; i < 8; i++) {
        // print_qn(i);
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 8; k++) {
            if (test_array_s16[i] != ptr_s16z[i * 8 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s16z[i * 8 + k], test_array_s16[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vsubs.s16 has %i errors\n", errors);

    unsigned int test_array_s32[] = {0x0000, 0xfefefeff, 0x00, 0xfefefeff, 0xfefefeff, 0x00, 0x01010101, 0x01010101};
    unsigned int* ptr_s32z = (unsigned int*)data_z;

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm volatile("   ee.vsubs.s32     q2, q1, q0");
    asm volatile("   ee.vsubs.s32     q3, q2, q1");
    asm volatile("   ee.vsubs.s32     q4, q3, q2");
    asm volatile("   ee.vsubs.s32     q5, q4, q3");
    asm volatile("   ee.vsubs.s32     q6, q5, q4");
    asm volatile("   ee.vsubs.s32     q7, q6, q5");
    asm volatile("   ee.vsubs.s32     q0, q7, q6");
    asm volatile("   ee.vsubs.s32     q1, q0, q7");

    for (int i = 0; i < 8; i++) {
        // print_qn(i);
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 4; k++) {
            if (test_array_s32[i] != ptr_s32z[i * 4 + k]) {
                printf("error at %i value %8.8x expected %8.8x in line: %i, in file %s\n", i, ptr_s32z[i * 4 + k], test_array_s32[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vsubs.s32 has %i errors\n", errors);
}

void test_translate_vsubs_s16_s3()
{
    for (int i = 0; i < 512; i++) {
        data_x[i * 2] = 1;
        data_y[i * 2] = 1;
        data_z[i * 2] = 0;
        data_x[i * 2 + 1] = 0;
        data_y[i * 2 + 1] = 0;
        data_z[i * 2 + 1] = 0;
    }
    int16_t* ptr_s16y = (int16_t*)data_y;
    int16_t* ptr_s16z = (int16_t*)data_z;
    for (int i = 0; i < 8; i++) {
        int k0 = i % 8;
        int k1 = (i + 1) % 8;
        int k2 = (i + 2) % 8;
        ptr_s16y[k2] = ptr_s16y[k1] + ptr_s16y[k0];
    }

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm volatile("   ee.vadds.s16     q2, q1, q0");
    asm volatile("   ee.vadds.s16     q3, q2, q1");
    asm volatile("   ee.vadds.s16     q4, q3, q2");
    asm volatile("   ee.vadds.s16     q5, q4, q3");
    asm volatile("   ee.vadds.s16     q6, q5, q4");
    asm volatile("   ee.vadds.s16     q7, q6, q5");
    asm volatile("   ee.vadds.s16     q0, q7, q6");
    asm volatile("   ee.vadds.s16     q1, q0, q7");

    int errors = 0;
    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 8; k++) {
            if (ptr_s16y[i] != ptr_s16z[i * 8 + k]) {
                printf("error at %i value %4.4x expected %4.4x in line: %i, in file %s\n", i, ptr_s16z[i * 16 + k], ptr_s16y[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vadds.s16 has %i errors\n", errors);
}

void test_translate_vsubs_s32_s3()
{
    for (int i = 0; i < 512; i++) {
        data_x[i * 2] = 1;
        data_y[i * 2] = 1;
        data_z[i * 2] = 0;
        data_x[i * 2 + 1] = 0;
        data_y[i * 2 + 1] = 0;
        data_z[i * 2 + 1] = 0;
    }
    int16_t* ptr_s16y = (int16_t*)data_y;
    int16_t* ptr_s16z = (int16_t*)data_z;
    for (int i = 0; i < 8; i++) {
        int k0 = i % 8;
        int k1 = (i + 1) % 8;
        int k2 = (i + 2) % 8;
        ptr_s16y[k2] = ptr_s16y[k1] + ptr_s16y[k0];
    }

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm volatile("   ee.vadds.s32     q2, q1, q0");
    asm volatile("   ee.vadds.s32     q3, q2, q1");
    asm volatile("   ee.vadds.s32     q4, q3, q2");
    asm volatile("   ee.vadds.s32     q5, q4, q3");
    asm volatile("   ee.vadds.s32     q6, q5, q4");
    asm volatile("   ee.vadds.s32     q7, q6, q5");
    asm volatile("   ee.vadds.s32     q0, q7, q6");
    asm volatile("   ee.vadds.s32     q1, q0, q7");

    int errors = 0;
    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 8; k++) {
            if (ptr_s16y[i] != ptr_s16z[i * 8 + k]) {
                printf("error at %i value %4.4x expected %4.4x in line: %i, in file %s\n", i, ptr_s16z[i * 16 + k], ptr_s16y[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vadds.s32 has %i errors\n", errors);
}

void test_translate_vmul_s3()
{
    for (int i = 0; i < 512; i++) {
        data_x[i] = 0x55;
        data_y[i] = 1;
        data_z[i] = 0;
    }
    int8_t* ptr_s8x = (int8_t*)data_x;
    int8_t* ptr_s8z = (int8_t*)data_z;
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    uint8_t* ptr_u8z = (uint8_t*)data_z;

    uint16_t* ptr_u16y = (uint16_t*)data_y;
    uint16_t* ptr_u16z = (uint16_t*)data_z;

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    int64_t temp;

    for (int i = 0; i < (1 << 5); i++) {
        temp = ((int64_t)0x000055 * 0x000055) >> i;
        ptr_u8z[i] = *((uint8_t*)&temp);
    }

    volatile int errors = 0;
    for (int i = 0; i < (1 << 5); i++) {
        asm("   mov      a4, %0":: "a"(i));
        asm("   wsr      a4, sar");
        asm volatile("   ee.vmul.s8     q2, q3, q4");
        read_q_reg(2, ptr_u8y);
        if (ptr_u8z[i] != ptr_u8y[0]) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_u8z[i], ptr_u8y[0], __LINE__, __FILE__);
            errors++;
        }
    }

    printf("ee.vmul.s8 has %i errors\n", errors);

    for (int i = 0; i < (1 << 5); i++) {
        asm("   mov      a4, %0":: "a"(i));
        asm("   wsr      a4, sar");
        asm volatile("   ee.vmul.u8     q2, q3, q4");
        read_q_reg(2, ptr_u8y);
        if (ptr_u8z[i] != ptr_u8y[0]) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_u8z[i], ptr_u8y[0], __LINE__, __FILE__);
            errors++;
        }
    }

    printf("ee.vmul.u8 has %i errors\n", errors);

    for (int i = 0; i < (1 << 5); i++) {
        temp = ((int64_t)0x00005555 * 0x00005555) >> i;
        ptr_u16z[i] = *((uint16_t*)&temp);
    }

    for (int i = 0; i < (1 << 5); i++) {
        asm("   mov      a4, %0":: "a"(i));
        asm("   wsr      a4, sar");
        asm volatile("   ee.vmul.s16     q2, q3, q4");
        read_q_reg(2, ptr_u8y);
        if (ptr_u16z[i] != ptr_u16y[0]) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_u16z[i], ptr_u16y[0], __LINE__, __FILE__);
            errors++;
        }
    }

    printf("ee.vmul.s16 has %i errors\n", errors);

    for (int i = 0; i < (1 << 5); i++) {
        asm("   mov      a4, %0":: "a"(i));
        asm("   wsr      a4, sar");
        asm volatile("   ee.vmul.u16     q2, q3, q4");
        read_q_reg(2, ptr_u8y);
        if (ptr_u16z[i] != ptr_u16y[0]) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_u16z[i], ptr_u16y[0], __LINE__, __FILE__);
            errors++;
        }
    }

    printf("ee.vmul.u16 has %i errors\n", errors);

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("  ee.vld.128.ip     q0, a12, 16");
    asm volatile("  ee.vld.128.ip     q1, a12, 16");

    asm volatile("   ee.vmul.s8.ld.incp     q2, a12, q1, q1, q0");
    asm volatile("   ee.vmul.s8.ld.incp     q3, a12, q1, q2, q1");
    asm volatile("   ee.vmul.s8.ld.incp     q4, a12, q1, q1, q0");
    asm volatile("   ee.vmul.s8.ld.incp     q5, a12, q1, q2, q1");
    asm volatile("   ee.vmul.s8.ld.incp     q6, a12, q1, q1, q0");
    asm volatile("   ee.vmul.s8.ld.incp     q7, a12, q1, q2, q1");

    for (int i = 2; i < 8; i++) {
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmul.s8.ld.incp has %i errors\n", errors);

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("  ee.vld.128.ip     q0, a12, 16");
    asm volatile("  ee.vld.128.ip     q1, a12, 16");

    asm volatile("   ee.vmul.u8.ld.incp     q2, a12, q1, q1, q0");
    asm volatile("   ee.vmul.u8.ld.incp     q3, a12, q1, q2, q1");
    asm volatile("   ee.vmul.u8.ld.incp     q4, a12, q1, q1, q0");
    asm volatile("   ee.vmul.u8.ld.incp     q5, a12, q1, q2, q1");
    asm volatile("   ee.vmul.u8.ld.incp     q6, a12, q1, q1, q0");
    asm volatile("   ee.vmul.u8.ld.incp     q7, a12, q1, q2, q1");

    for (int i = 2; i < 8; i++) {
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmul.u8.ld.incp has %i errors\n", errors);

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("  ee.vld.128.ip     q0, a12, 16");
    asm volatile("  ee.vld.128.ip     q1, a12, 16");

    asm volatile("   ee.vmul.s16.ld.incp     q2, a12, q1, q1, q0");
    asm volatile("   ee.vmul.s16.ld.incp     q3, a12, q1, q2, q1");
    asm volatile("   ee.vmul.s16.ld.incp     q4, a12, q1, q1, q0");
    asm volatile("   ee.vmul.s16.ld.incp     q5, a12, q1, q2, q1");
    asm volatile("   ee.vmul.s16.ld.incp     q6, a12, q1, q1, q0");
    asm volatile("   ee.vmul.s16.ld.incp     q7, a12, q1, q2, q1");

    for (int i = 2; i < 8; i++) {
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmul.s16.ld.incp has %i errors\n", errors);

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8x));
    asm volatile("  ee.vld.128.ip     q0, a12, 16");
    asm volatile("  ee.vld.128.ip     q1, a12, 16");

    asm volatile("   ee.vmul.u16.ld.incp     q2, a12, q1, q1, q0");
    asm volatile("   ee.vmul.u16.ld.incp     q3, a12, q1, q2, q1");
    asm volatile("   ee.vmul.u16.ld.incp     q4, a12, q1, q1, q0");
    asm volatile("   ee.vmul.u16.ld.incp     q5, a12, q1, q2, q1");
    asm volatile("   ee.vmul.u16.ld.incp     q6, a12, q1, q1, q0");
    asm volatile("   ee.vmul.u16.ld.incp     q7, a12, q1, q2, q1");

    for (int i = 2; i < 8; i++) {
        read_q_reg(i, &data_z[i * 16]);
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i], __LINE__, __FILE__);
                errors++;
            }
        }
    }

    printf("ee.vmul.u16.ld.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8z));
    asm volatile("   ee.vmul.s8.st.incp     q0, a12, q0, q1, q0");
    asm volatile("   ee.vmul.s8.st.incp     q1, a12, q0, q1, q0");
    asm volatile("   ee.vmul.s8.st.incp     q2, a12, q0, q1, q0");
    asm volatile("   ee.vmul.s8.st.incp     q3, a12, q0, q2, q1");
    asm volatile("   ee.vmul.s8.st.incp     q4, a12, q0, q1, q0");
    asm volatile("   ee.vmul.s8.st.incp     q5, a12, q0, q2, q1");
    asm volatile("   ee.vmul.s8.st.incp     q6, a12, q0, q1, q0");
    asm volatile("   ee.vmul.s8.st.incp     q7, a12, q0, q2, q1");

    for (int i = 0; i < 8; i++) {
        // print_qn(i);
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i * 16 + k] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i * 16 + k], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmul.s8.st.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8z));
    asm volatile("   ee.vmul.u8.st.incp     q0, a12, q0, q1, q0");
    asm volatile("   ee.vmul.u8.st.incp     q1, a12, q0, q1, q0");
    asm volatile("   ee.vmul.u8.st.incp     q2, a12, q0, q1, q0");
    asm volatile("   ee.vmul.u8.st.incp     q3, a12, q0, q2, q1");
    asm volatile("   ee.vmul.u8.st.incp     q4, a12, q0, q1, q0");
    asm volatile("   ee.vmul.u8.st.incp     q5, a12, q0, q2, q1");
    asm volatile("   ee.vmul.u8.st.incp     q6, a12, q0, q1, q0");
    asm volatile("   ee.vmul.u8.st.incp     q7, a12, q0, q2, q1");

    for (int i = 0; i < 8; i++) {
        // print_qn(i);
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i * 16 + k] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i * 16 + k], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmul.u8.st.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8z));
    asm volatile("   ee.vmul.s16.st.incp     q0, a12, q0, q1, q0");
    asm volatile("   ee.vmul.s16.st.incp     q1, a12, q0, q1, q0");
    asm volatile("   ee.vmul.s16.st.incp     q2, a12, q0, q1, q0");
    asm volatile("   ee.vmul.s16.st.incp     q3, a12, q0, q2, q1");
    asm volatile("   ee.vmul.s16.st.incp     q4, a12, q0, q1, q0");
    asm volatile("   ee.vmul.s16.st.incp     q5, a12, q0, q2, q1");
    asm volatile("   ee.vmul.s16.st.incp     q6, a12, q0, q1, q0");
    asm volatile("   ee.vmul.s16.st.incp     q7, a12, q0, q2, q1");

    for (int i = 0; i < 8; i++) {
        // print_qn(i);
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i * 16 + k] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i * 16 + k], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmul.s16.st.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("  mov     a12, %0" :: "a"(ptr_s8z));
    asm volatile("   ee.vmul.u16.st.incp     q0, a12, q0, q1, q0");
    asm volatile("   ee.vmul.u16.st.incp     q1, a12, q0, q1, q0");
    asm volatile("   ee.vmul.u16.st.incp     q2, a12, q0, q1, q0");
    asm volatile("   ee.vmul.u16.st.incp     q3, a12, q0, q2, q1");
    asm volatile("   ee.vmul.u16.st.incp     q4, a12, q0, q1, q0");
    asm volatile("   ee.vmul.u16.st.incp     q5, a12, q0, q2, q1");
    asm volatile("   ee.vmul.u16.st.incp     q6, a12, q0, q1, q0");
    asm volatile("   ee.vmul.u16.st.incp     q7, a12, q0, q2, q1");

    for (int i = 0; i < 8; i++) {
        // print_qn(i);
        for (int k = 0; k < 16; k++) {
            if (ptr_s8x[i * 16 + k] != ptr_s8z[i * 16 + k]) {
                printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i * 16 + k], ptr_s8x[i * 16 + k], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmul.u16.st.incp has %i errors\n", errors);
}

static uint8_t compare_cmul_result[] = {0x7b, 0x75, 0x88, 0x16, 0x79, 0x71, 0xa0, 0x48, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x77, 0x6d, 0xc0, 0x8a, 0x75, 0x69, 0xe8, 0xdc, 0x89, 0x97, 0x04, 0x08, 0xa1, 0xc9, 0x04, 0x08, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f, 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0xc1, 0x0b, 0x04, 0x08, 0xe9, 0x5d, 0x04, 0x08};

void test_translate_cmul_s3()
{
    for (int i = 0; i < 512; i++) {
        data_x[i] = i + 1;
        data_y[i] = i + 10;
        data_z[i] = 0;
    }
    uint8_t* ptr_u8x = (uint8_t*)data_x;
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    uint8_t* ptr_u8z = (uint8_t*)data_z;
    int errors = 0;

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    int sar_shift = 3;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    asm volatile("   ee.cmul.s16     q2, q1, q0, 0");
    asm volatile("   ee.cmul.s16     q3, q1, q0, 1");
    asm volatile("   ee.cmul.s16     q4, q1, q0, 2");
    asm volatile("   ee.cmul.s16     q5, q1, q0, 3");
    for (int i = 0; i < 4; i++) {
        // print_qn(i + 2);
        read_q_reg(i + 2, &ptr_u8z[i * 16]);
        // for (int k = 0; k < 16; k++)
        // {
        //     if (ptr_s8x[i] != ptr_s8z[i*16 + k])
        //     {
        //         printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_s8z[i*16 + k], ptr_s8x[i], __LINE__, __FILE__);
        //         errors++;
        //     }
        // }
    }
    for (int i = 0; i < 4 * 16; i++) {
        if (compare_cmul_result[i] != ptr_u8z[i]) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_u8z[i], ptr_u8z[i], __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.cmul.s16 has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    /* printf above may have changed SAR */
    asm volatile("   wsr     %0, sar" :: "a"(sar_shift));
    asm volatile("  mov     a12, %0" :: "a"(ptr_u8y));
    asm volatile("   ee.cmul.s16.ld.incp     q6, a12, q2, q1, q0, 0");
    asm volatile("   ee.cmul.s16.ld.incp     q7, a12, q3, q1, q0, 1");
    asm volatile("   ee.cmul.s16.st.incp     q0, a12, q4, q1, q0, 2");
    asm volatile("   ee.cmul.s16.st.incp     q1, a12, q5, q1, q0, 3");

    for (int i = 0; i < 4; i++) {
        // print_qn(i + 2);
        read_q_reg(i + 2, &ptr_u8z[i * 16]);
    }
    for (int i = 0; i < 4 * 16; i++) {
        if (compare_cmul_result[i] != ptr_u8z[i]) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_u8z[i], compare_cmul_result[i], __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 2; i++) {
        // print_qn(i + 6);
        read_q_reg(i + 6, &ptr_u8z[i * 16]);
    }
    for (int i = 0; i < 2 * 16; i++) {
        if (ptr_u8z[i] != ptr_u8y[i]) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_u8y[i], ptr_u8z[i], __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.cmul.s16.ld.incp has %i errors\n", errors);
    for (int i = 0; i < 2 * 16; i++) {
        if (ptr_u8x[i] != ptr_u8y[i + 2 * 16]) {
            printf("error at %i value %2.2x expected %2.2x in line: %i, in file %s\n", i, ptr_u8y[ + 2 * 16], ptr_u8x[i], __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.cmul.s16.st.incp has %i errors\n", errors);

}

void test_translate_vmulas_accx_s3()
{
    for (int i = 0; i < 512; i++) {
        data_x[i] = 1;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }
    uint8_t* ptr_u8z = (uint8_t*)data_z;

    int errors = 0;
    uint64_t result_acc;

    int sar_shift = 0;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx  q1, q2");
    asm volatile("   ee.vmulas.s8.accx  q3, q4");
    asm volatile("   ee.vmulas.s8.accx  q5, q6");
    asm volatile("   ee.vmulas.s8.accx  q7, q0");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    if (result_acc != 4 * 16) {
        printf("error at value %12.12llx expected %4.4x in line: %i, in file %s\n", result_acc, 4 * 16, __LINE__, __FILE__);
        errors++;
    }
    printf("ee.vmulas.s8.accx has %i errors\n", errors);

    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.u8.accx  q1, q2");
    asm volatile("   ee.vmulas.u8.accx  q3, q4");
    asm volatile("   ee.vmulas.u8.accx  q5, q6");
    asm volatile("   ee.vmulas.u8.accx  q7, q0");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    if (result_acc != 4 * 16) {
        printf("error at value %12.12llx expected %4.4x in line: %i, in file %s\n", result_acc, 4 * 16, __LINE__, __FILE__);
        errors++;
    }
    printf("ee.vmulas.u8.accx has %i errors\n", errors);

    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.s16.accx  q1, q2");
    asm volatile("   ee.vmulas.s16.accx  q3, q4");
    asm volatile("   ee.vmulas.s16.accx  q5, q6");
    asm volatile("   ee.vmulas.s16.accx  q7, q0");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    uint64_t expected_acc = ((8 * 4) * (0x101 * 0x101));
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    printf("ee.vmulas.s16.accx has %i errors\n", errors);

    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.u16.accx  q1, q2");
    asm volatile("   ee.vmulas.u16.accx  q3, q4");
    asm volatile("   ee.vmulas.u16.accx  q5, q6");
    asm volatile("   ee.vmulas.u16.accx  q7, q0");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc = ((8 * 4) * (0x101 * 0x101));
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    printf("ee.vmulas.u16.accx has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q0, a12, 16, q1, q2");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q1, a12, 16, q1, q2");
    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q2, a12, 16, q1, q0");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q3, a12, 16, q0, q1");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q4, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q5, a12, 16, q2, q3");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q6, a12, 16, q4, q5");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q7, a12, 16, q5, q4");
    asm volatile("   ee.vmulas.s8.accx         q6, q7");
    asm volatile("   ee.vmulas.s8.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc = 4 * 16 * 4 * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    printf("ee.vmulas.s8.accx.ld.ip has %i errors\n", errors);

    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.u8.accx.ld.ip   q0, a12, 16, q1, q2");
    asm volatile("   ee.vmulas.u8.accx.ld.ip   q1, a12, 16, q1, q2");
    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.u8.accx.ld.ip   q2, a12, 16, q1, q0");
    asm volatile("   ee.vmulas.u8.accx.ld.ip   q3, a12, 16, q0, q1");
    asm volatile("   ee.vmulas.u8.accx.ld.ip   q4, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.u8.accx.ld.ip   q5, a12, 16, q2, q3");
    asm volatile("   ee.vmulas.u8.accx.ld.ip   q6, a12, 16, q4, q5");
    asm volatile("   ee.vmulas.u8.accx.ld.ip   q7, a12, 16, q5, q4");
    asm volatile("   ee.vmulas.u8.accx         q6, q7");
    asm volatile("   ee.vmulas.u8.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc = 4 * 16 * 4 * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    printf("ee.vmulas.u8.accx.ld.ip has %i errors\n", errors);

    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.s16.accx.ld.ip   q0, a12, 16, q1, q2");
    asm volatile("   ee.vmulas.s16.accx.ld.ip   q1, a12, 16, q1, q2");
    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.s16.accx.ld.ip   q2, a12, 16, q1, q0");
    asm volatile("   ee.vmulas.s16.accx.ld.ip   q3, a12, 16, q0, q1");
    asm volatile("   ee.vmulas.s16.accx.ld.ip   q4, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.s16.accx.ld.ip   q5, a12, 16, q2, q3");
    asm volatile("   ee.vmulas.s16.accx.ld.ip   q6, a12, 16, q4, q5");
    asm volatile("   ee.vmulas.s16.accx.ld.ip   q7, a12, 16, q5, q4");
    asm volatile("   ee.vmulas.s16.accx         q6, q7");
    asm volatile("   ee.vmulas.s16.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc = 4 * 8 * (0x202 * 0x202) * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    printf("ee.vmulas.s16.accx.ld.ip has %i errors\n", errors);

    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.u16.accx.ld.ip   q0, a12, 16, q1, q2");
    asm volatile("   ee.vmulas.u16.accx.ld.ip   q1, a12, 16, q1, q2");
    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.u16.accx.ld.ip   q2, a12, 16, q1, q0");
    asm volatile("   ee.vmulas.u16.accx.ld.ip   q3, a12, 16, q0, q1");
    asm volatile("   ee.vmulas.u16.accx.ld.ip   q4, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.u16.accx.ld.ip   q5, a12, 16, q2, q3");
    asm volatile("   ee.vmulas.u16.accx.ld.ip   q6, a12, 16, q4, q5");
    asm volatile("   ee.vmulas.u16.accx.ld.ip   q7, a12, 16, q5, q4");
    asm volatile("   ee.vmulas.u16.accx         q6, q7");
    asm volatile("   ee.vmulas.u16.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc = 4 * 8 * (0x202 * 0x202) * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    printf("ee.vmulas.u16.accx.ld.ip has %i errors\n", errors);

    int xp_update = 16;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a13, %0":: "a"(xp_update));

    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.xp   q0, a12, a13, q1, q2");
    asm volatile("   ee.vmulas.s8.accx.ld.xp   q1, a12, a13, q1, q2");
    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.xp   q2, a12, a13, q1, q0");
    asm volatile("   ee.vmulas.s8.accx.ld.xp   q3, a12, a13, q0, q1");
    asm volatile("   ee.vmulas.s8.accx.ld.xp   q4, a12, a13, q3, q2");
    asm volatile("   ee.vmulas.s8.accx.ld.xp   q5, a12, a13, q2, q3");
    asm volatile("   ee.vmulas.s8.accx.ld.xp   q6, a12, a13, q4, q5");
    asm volatile("   ee.vmulas.s8.accx.ld.xp   q7, a12, a13, q5, q4");
    asm volatile("   ee.vmulas.s8.accx         q6, q7");
    asm volatile("   ee.vmulas.s8.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc = 4 * 16 * 4 * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    printf("ee.vmulas.s8.accx.ld.xp has %i errors\n", errors);

    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.u8.accx.ld.xp   q0, a12, a13, q1, q2");
    asm volatile("   ee.vmulas.u8.accx.ld.xp   q1, a12, a13, q1, q2");
    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.u8.accx.ld.xp   q2, a12, a13, q1, q0");
    asm volatile("   ee.vmulas.u8.accx.ld.xp   q3, a12, a13, q0, q1");
    asm volatile("   ee.vmulas.u8.accx.ld.xp   q4, a12, a13, q3, q2");
    asm volatile("   ee.vmulas.u8.accx.ld.xp   q5, a12, a13, q2, q3");
    asm volatile("   ee.vmulas.u8.accx.ld.xp   q6, a12, a13, q4, q5");
    asm volatile("   ee.vmulas.u8.accx.ld.xp   q7, a12, a13, q5, q4");
    asm volatile("   ee.vmulas.u8.accx         q6, q7");
    asm volatile("   ee.vmulas.u8.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc = 4 * 16 * 4 * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    printf("ee.vmulas.u8.accx.ld.xp has %i errors\n", errors);

    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.s16.accx.ld.xp   q0, a12, a13, q1, q2");
    asm volatile("   ee.vmulas.s16.accx.ld.xp   q1, a12, a13, q1, q2");
    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.s16.accx.ld.xp   q2, a12, a13, q1, q0");
    asm volatile("   ee.vmulas.s16.accx.ld.xp   q3, a12, a13, q0, q1");
    asm volatile("   ee.vmulas.s16.accx.ld.xp   q4, a12, a13, q3, q2");
    asm volatile("   ee.vmulas.s16.accx.ld.xp   q5, a12, a13, q2, q3");
    asm volatile("   ee.vmulas.s16.accx.ld.xp   q6, a12, a13, q4, q5");
    asm volatile("   ee.vmulas.s16.accx.ld.xp   q7, a12, a13, q5, q4");
    asm volatile("   ee.vmulas.s16.accx         q6, q7");
    asm volatile("   ee.vmulas.s16.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc = 4 * 8 * (0x202 * 0x202) * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    printf("ee.vmulas.s16.accx.ld.xp has %i errors\n", errors);

    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.u16.accx.ld.xp   q0, a12, a13, q1, q2");
    asm volatile("   ee.vmulas.u16.accx.ld.xp   q1, a12, a13, q1, q2");
    asm volatile("  ee.zero.accx");
    asm volatile("   ee.vmulas.u16.accx.ld.xp   q2, a12, a13, q1, q0");
    asm volatile("   ee.vmulas.u16.accx.ld.xp   q3, a12, a13, q0, q1");
    asm volatile("   ee.vmulas.u16.accx.ld.xp   q4, a12, a13, q3, q2");
    asm volatile("   ee.vmulas.u16.accx.ld.xp   q5, a12, a13, q2, q3");
    asm volatile("   ee.vmulas.u16.accx.ld.xp   q6, a12, a13, q4, q5");
    asm volatile("   ee.vmulas.u16.accx.ld.xp   q7, a12, a13, q5, q4");
    asm volatile("   ee.vmulas.u16.accx         q6, q7");
    asm volatile("   ee.vmulas.u16.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc = 4 * 8 * (0x202 * 0x202) * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    printf("ee.vmulas.u16.accx.ld.xp has %i errors\n", errors);

    // The for qup
    int qup_shift = 3;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a13, %0":: "a"(data_z));

    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");

    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q0, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q1, a12, 16, q3, q2");
    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.ip       q2, a12, 16, q1, q0");
    asm volatile("   ee.vmulas.s8.accx.ld.ip       q3, a12, 16, q0, q1");
    asm volatile("   ee.vld.128.ip  q0, a13, 16");
    asm volatile("   ee.vld.128.ip  q1, a13, 16");
    asm volatile("   ee.vmulas.s8.accx.ld.ip.qup   q4, a12, 16, q3, q2, q0, q1");
    asm volatile("   ee.vmulas.s8.accx.ld.ip.qup   q5, a12, 16, q2, q3, q1, q0");
    asm volatile("   ee.vmulas.s8.accx.ld.ip.qup   q6, a12, 16, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.s8.accx.ld.ip.qup   q7, a12, 16, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.s8.accx         q6, q7");
    asm volatile("   ee.vmulas.s8.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc = 4 * 16 * 4 * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    read_q_reg(0, &ptr_u8z[512]);
    for (int i = 0 ; i < 16 ; i++) {
        uint8_t expected_val = ptr_u8z[i] + 6;
        if (ptr_u8z[512 + i] != expected_val) {
            printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8z[512 + i], expected_val, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s8.accx.ld.ip.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a13, %0":: "a"(data_z));

    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");

    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q0, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q1, a12, 16, q3, q2");
    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.u8.accx.ld.ip       q2, a12, 16, q1, q0");
    asm volatile("   ee.vmulas.u8.accx.ld.ip       q3, a12, 16, q0, q1");
    asm volatile("   ee.vld.128.ip  q0, a13, 16");
    asm volatile("   ee.vld.128.ip  q1, a13, 16");
    asm volatile("   ee.vmulas.u8.accx.ld.ip.qup   q4, a12, 16, q3, q2, q0, q1");
    asm volatile("   ee.vmulas.u8.accx.ld.ip.qup   q5, a12, 16, q2, q3, q1, q0");
    asm volatile("   ee.vmulas.u8.accx.ld.ip.qup   q6, a12, 16, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.u8.accx.ld.ip.qup   q7, a12, 16, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.u8.accx         q6, q7");
    asm volatile("   ee.vmulas.u8.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc = 4 * 16 * 4 * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    read_q_reg(0, &ptr_u8z[512]);
    for (int i = 0 ; i < 16 ; i++) {
        uint8_t expected_val = ptr_u8z[i] + 6;
        if (ptr_u8z[512 + i] != expected_val) {
            printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8z[512 + i], expected_val, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u8.accx.ld.ip.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a13, %0":: "a"(data_z));

    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");

    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q0, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q1, a12, 16, q3, q2");
    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.s16.accx.ld.ip       q2, a12, 16, q1, q0");
    asm volatile("   ee.vmulas.s16.accx.ld.ip       q3, a12, 16, q0, q1");
    asm volatile("   ee.vld.128.ip  q0, a13, 16");
    asm volatile("   ee.vld.128.ip  q1, a13, 16");
    asm volatile("   ee.vmulas.s16.accx.ld.ip.qup   q4, a12, 16, q3, q2, q0, q1");
    asm volatile("   ee.vmulas.s16.accx.ld.ip.qup   q5, a12, 16, q2, q3, q1, q0");
    asm volatile("   ee.vmulas.s16.accx.ld.ip.qup   q6, a12, 16, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.s16.accx.ld.ip.qup   q7, a12, 16, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.s16.accx         q6, q7");
    asm volatile("   ee.vmulas.s16.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc =  4 * 8 * (0x202 * 0x202) * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    read_q_reg(0, &ptr_u8z[512]);
    for (int i = 0 ; i < 16 ; i++) {
        uint8_t expected_val = ptr_u8z[i] + 6;
        if (ptr_u8z[512 + i] != expected_val) {
            printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8z[512 + i], expected_val, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s16.accx.ld.ip.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a13, %0":: "a"(data_z));

    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");

    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q0, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q1, a12, 16, q3, q2");
    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.u16.accx.ld.ip       q2, a12, 16, q1, q0");
    asm volatile("   ee.vmulas.u16.accx.ld.ip       q3, a12, 16, q0, q1");
    asm volatile("   ee.vld.128.ip  q0, a13, 16");
    asm volatile("   ee.vld.128.ip  q1, a13, 16");
    asm volatile("   ee.vmulas.u16.accx.ld.ip.qup   q4, a12, 16, q3, q2, q0, q1");
    asm volatile("   ee.vmulas.u16.accx.ld.ip.qup   q5, a12, 16, q2, q3, q1, q0");
    asm volatile("   ee.vmulas.u16.accx.ld.ip.qup   q6, a12, 16, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.u16.accx.ld.ip.qup   q7, a12, 16, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.u16.accx         q6, q7");
    asm volatile("   ee.vmulas.u16.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc =  4 * 8 * (0x202 * 0x202) * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    read_q_reg(0, &ptr_u8z[512]);
    for (int i = 0 ; i < 16 ; i++) {
        uint8_t expected_val = ptr_u8z[i] + 6;
        if (ptr_u8z[512 + i] != expected_val) {
            printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8z[512 + i], expected_val, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u16.accx.ld.ip.qup has %i errors\n", errors);

    // xp...
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a13, %0":: "a"(data_z));
    asm("   mov      a11, %0":: "a"(xp_update));

    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");

    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q0, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q1, a12, 16, q3, q2");
    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.xp       q2, a12, a11, q1, q0");
    asm volatile("   ee.vmulas.s8.accx.ld.xp       q3, a12, a11, q0, q1");
    asm volatile("   ee.vld.128.ip  q0, a13, 16");
    asm volatile("   ee.vld.128.ip  q1, a13, 16");
    asm volatile("   ee.vmulas.s8.accx.ld.xp.qup   q4, a12, a11, q3, q2, q0, q1");
    asm volatile("   ee.vmulas.s8.accx.ld.xp.qup   q5, a12, a11, q2, q3, q1, q0");
    asm volatile("   ee.vmulas.s8.accx.ld.xp.qup   q6, a12, a11, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.s8.accx.ld.xp.qup   q7, a12, a11, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.s8.accx         q6, q7");
    asm volatile("   ee.vmulas.s8.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc = 4 * 16 * 4 * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    read_q_reg(0, &ptr_u8z[512]);
    for (int i = 0 ; i < 16 ; i++) {
        uint8_t expected_val = ptr_u8z[i] + 6;
        if (ptr_u8z[512 + i] != expected_val) {
            printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8z[512 + i], expected_val, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s8.accx.ld.xp.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a13, %0":: "a"(data_z));

    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");
    asm("   mov      a11, %0":: "a"(xp_update));

    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q0, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q1, a12, 16, q3, q2");
    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.u8.accx.ld.xp       q2, a12, a11, q1, q0");
    asm volatile("   ee.vmulas.u8.accx.ld.xp       q3, a12, a11, q0, q1");
    asm volatile("   ee.vld.128.ip  q0, a13, 16");
    asm volatile("   ee.vld.128.ip  q1, a13, 16");
    asm volatile("   ee.vmulas.u8.accx.ld.xp.qup   q4, a12, a11, q3, q2, q0, q1");
    asm volatile("   ee.vmulas.u8.accx.ld.xp.qup   q5, a12, a11, q2, q3, q1, q0");
    asm volatile("   ee.vmulas.u8.accx.ld.xp.qup   q6, a12, a11, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.u8.accx.ld.xp.qup   q7, a12, a11, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.u8.accx         q6, q7");
    asm volatile("   ee.vmulas.u8.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc = 4 * 16 * 4 * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    read_q_reg(0, &ptr_u8z[512]);
    for (int i = 0 ; i < 16 ; i++) {
        uint8_t expected_val = ptr_u8z[i] + 6;
        if (ptr_u8z[512 + i] != expected_val) {
            printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8z[512 + i], expected_val, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u8.accx.ld.ip.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a13, %0":: "a"(data_z));
    asm("   mov      a11, %0":: "a"(xp_update));

    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");

    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q0, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q1, a12, 16, q3, q2");
    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.s16.accx.ld.xp       q2, a12, a11, q1, q0");
    asm volatile("   ee.vmulas.s16.accx.ld.xp       q3, a12, a11, q0, q1");
    asm volatile("   ee.vld.128.ip  q0, a13, 16");
    asm volatile("   ee.vld.128.ip  q1, a13, 16");
    asm volatile("   ee.vmulas.s16.accx.ld.xp.qup   q4, a12, a11, q3, q2, q0, q1");
    asm volatile("   ee.vmulas.s16.accx.ld.xp.qup   q5, a12, a11, q2, q3, q1, q0");
    asm volatile("   ee.vmulas.s16.accx.ld.xp.qup   q6, a12, a11, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.s16.accx.ld.xp.qup   q7, a12, a11, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.s16.accx         q6, q7");
    asm volatile("   ee.vmulas.s16.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc =  4 * 8 * (0x202 * 0x202) * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    read_q_reg(0, &ptr_u8z[512]);
    for (int i = 0 ; i < 16 ; i++) {
        uint8_t expected_val = ptr_u8z[i] + 6;
        if (ptr_u8z[512 + i] != expected_val) {
            printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8z[512 + i], expected_val, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s16.accx.ld.xp.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a13, %0":: "a"(data_z));
    asm("   mov      a11, %0":: "a"(xp_update));

    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");

    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q0, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.s8.accx.ld.ip   q1, a12, 16, q3, q2");
    asm volatile("   ee.zero.accx");
    asm volatile("   ee.vmulas.u16.accx.ld.xp       q2, a12, a11, q1, q0");
    asm volatile("   ee.vmulas.u16.accx.ld.xp       q3, a12, a11, q0, q1");
    asm volatile("   ee.vld.128.ip  q0, a13, 16");
    asm volatile("   ee.vld.128.ip  q1, a13, 16");
    asm volatile("   ee.vmulas.u16.accx.ld.xp.qup   q4, a12, a11, q3, q2, q0, q1");
    asm volatile("   ee.vmulas.u16.accx.ld.xp.qup   q5, a12, a11, q2, q3, q1, q0");
    asm volatile("   ee.vmulas.u16.accx.ld.xp.qup   q6, a12, a11, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.u16.accx.ld.xp.qup   q7, a12, a11, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.u16.accx         q6, q7");
    asm volatile("   ee.vmulas.u16.accx         q7, q6");

    read_accx_reg(&result_acc);
    printf("acct_local = %12.12llx\n", result_acc);
    expected_acc =  4 * 8 * (0x202 * 0x202) * 2;
    if (result_acc != expected_acc) {
        printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", result_acc, expected_acc, __LINE__, __FILE__);
        errors++;
    }
    read_q_reg(0, &ptr_u8z[512]);
    for (int i = 0 ; i < 16 ; i++) {
        uint8_t expected_val = ptr_u8z[i] + 6;
        if (ptr_u8z[512 + i] != expected_val) {
            printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8z[512 + i], expected_val, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u16.accx.ld.xp.qup has %i errors\n", errors);
}

void test_translate_vmulas_qacc_s3()
{
    for (int i = 0; i < 512; i++) {
        data_x[i] = 1;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }
    uint8_t* ptr_u8w = (uint8_t*)data_w;
    int errors = 0;

    int sar_shift = 0;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s8.qacc  q1, q2");
    asm volatile("   ee.vmulas.s8.qacc  q3, q4");
    asm volatile("   ee.vmulas.s8.qacc  q5, q6");
    asm volatile("   ee.vmulas.s8.qacc  q7, q0");

    read_qacc_reg(ptr_u8w);
    QACC_reg q_req_l;
    QACC_reg q_req_h;

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    uint64_t expected_value;
    expected_value = 4;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s8.qacc has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u8.qacc  q1, q2");
    asm volatile("   ee.vmulas.u8.qacc  q3, q4");
    asm volatile("   ee.vmulas.u8.qacc  q5, q6");
    asm volatile("   ee.vmulas.u8.qacc  q7, q0");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 4;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.u20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u8.qacc has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s16.qacc  q1, q2");
    asm volatile("   ee.vmulas.s16.qacc  q3, q4");
    asm volatile("   ee.vmulas.s16.qacc  q5, q6");
    asm volatile("   ee.vmulas.s16.qacc  q7, q0");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s16.qacc has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u16.qacc  q1, q2");
    asm volatile("   ee.vmulas.u16.qacc  q3, q4");
    asm volatile("   ee.vmulas.u16.qacc  q5, q6");
    asm volatile("   ee.vmulas.u16.qacc  q7, q0");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s16.qacc has %i errors\n", errors);

// ip...
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip   q0, a12, 16, q1, q2");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip   q1, a12, 16, q1, q2");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip   q2, a12, 16, q1, q0");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip   q3, a12, 16, q0, q1");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip   q4, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip   q5, a12, 16, q2, q3");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip   q6, a12, 16, q4, q5");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip   q7, a12, 16, q5, q4");
    asm volatile("   ee.vmulas.s8.qacc         q6, q7");
    asm volatile("   ee.vmulas.s8.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x02 * 0x02 * 8;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s8.qacc.ld.ip has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip   q0, a12, 16, q1, q2");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip   q1, a12, 16, q1, q2");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip   q2, a12, 16, q1, q0");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip   q3, a12, 16, q0, q1");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip   q4, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip   q5, a12, 16, q2, q3");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip   q6, a12, 16, q4, q5");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip   q7, a12, 16, q5, q4");
    asm volatile("   ee.vmulas.u8.qacc         q6, q7");
    asm volatile("   ee.vmulas.u8.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x02 * 0x02 * 8;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.u20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.u20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u8.qacc.ld.ip has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip   q0, a12, 16, q1, q2");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip   q1, a12, 16, q1, q2");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip   q2, a12, 16, q1, q0");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip   q3, a12, 16, q0, q1");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip   q4, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip   q5, a12, 16, q2, q3");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip   q6, a12, 16, q4, q5");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip   q7, a12, 16, q5, q4");
    asm volatile("   ee.vmulas.s16.qacc         q6, q7");
    asm volatile("   ee.vmulas.s16.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202 * 8;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s16.qacc.ld.ip has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip   q0, a12, 16, q1, q2");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip   q1, a12, 16, q1, q2");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip   q2, a12, 16, q1, q0");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip   q3, a12, 16, q0, q1");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip   q4, a12, 16, q3, q2");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip   q5, a12, 16, q2, q3");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip   q6, a12, 16, q4, q5");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip   q7, a12, 16, q5, q4");
    asm volatile("   ee.vmulas.u16.qacc         q6, q7");
    asm volatile("   ee.vmulas.u16.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202 * 8;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u16.qacc.ld.ip has %i errors\n", errors);

// xp ...
    int xp_update = 16;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a11, %0":: "a"(xp_update));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp   q0, a12, a11, q1, q2");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp   q1, a12, a11, q1, q2");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp   q2, a12, a11, q1, q0");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp   q3, a12, a11, q0, q1");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp   q4, a12, a11, q3, q2");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp   q5, a12, a11, q2, q3");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp   q6, a12, a11, q4, q5");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp   q7, a12, a11, q5, q4");
    asm volatile("   ee.vmulas.s8.qacc         q6, q7");
    asm volatile("   ee.vmulas.s8.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x02 * 0x02 * 8;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s8.qacc.ld.xp has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a11, %0":: "a"(xp_update));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp   q0, a12, a11, q1, q2");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp   q1, a12, a11, q1, q2");
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp   q2, a12, a11, q1, q0");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp   q3, a12, a11, q0, q1");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp   q4, a12, a11, q3, q2");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp   q5, a12, a11, q2, q3");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp   q6, a12, a11, q4, q5");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp   q7, a12, a11, q5, q4");
    asm volatile("   ee.vmulas.u8.qacc         q6, q7");
    asm volatile("   ee.vmulas.u8.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x02 * 0x02 * 8;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.u20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.u20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u8.qacc.ld.xp has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a11, %0":: "a"(xp_update));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp   q0, a12, a11, q1, q2");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp   q1, a12, a11, q1, q2");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp   q2, a12, a11, q1, q0");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp   q3, a12, a11, q0, q1");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp   q4, a12, a11, q3, q2");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp   q5, a12, a11, q2, q3");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp   q6, a12, a11, q4, q5");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp   q7, a12, a11, q5, q4");
    asm volatile("   ee.vmulas.s16.qacc         q6, q7");
    asm volatile("   ee.vmulas.s16.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202 * 8;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s16.qacc.ld.xp has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a11, %0":: "a"(xp_update));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp   q0, a12, a11, q1, q2");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp   q1, a12, a11, q1, q2");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp   q2, a12, a11, q1, q0");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp   q3, a12, a11, q0, q1");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp   q4, a12, a11, q3, q2");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp   q5, a12, a11, q2, q3");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp   q6, a12, a11, q4, q5");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp   q7, a12, a11, q5, q4");
    asm volatile("   ee.vmulas.u16.qacc         q6, q7");
    asm volatile("   ee.vmulas.u16.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202 * 8;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u16.qacc.ld.xp has %i errors\n", errors);

// ldbc...

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp   q0, a12, q1, q2");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp   q1, a12, q1, q2");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp   q2, a12, q1, q0");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp   q3, a12, q0, q1");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp   q4, a12, q3, q2");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp   q5, a12, q2, q3");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp   q6, a12, q4, q5");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp   q7, a12, q5, q4");
    asm volatile("   ee.vmulas.s8.qacc         q6, q7");
    asm volatile("   ee.vmulas.s8.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x02 * 0x02 * 8;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s8.qacc.ldbc.incp has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp   q0, a12, q1, q2");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp   q1, a12, q1, q2");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp   q2, a12, q1, q0");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp   q3, a12, q0, q1");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp   q4, a12, q3, q2");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp   q5, a12, q2, q3");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp   q6, a12, q4, q5");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp   q7, a12, q5, q4");
    asm volatile("   ee.vmulas.u8.qacc         q6, q7");
    asm volatile("   ee.vmulas.u8.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x02 * 0x02 * 8;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.u20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.u20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u8.qacc.ldbc.incp has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp   q0, a12, q1, q2");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp   q1, a12, q1, q2");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp   q2, a12, q1, q0");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp   q3, a12, q0, q1");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp   q4, a12, q3, q2");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp   q5, a12, q2, q3");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp   q6, a12, q4, q5");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp   q7, a12, q5, q4");
    asm volatile("   ee.vmulas.s16.qacc         q6, q7");
    asm volatile("   ee.vmulas.s16.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202 * 8;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s16.qacc.ldbc.incp has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp   q0, a12, q1, q2");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp   q1, a12, q1, q2");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp   q2, a12, q1, q0");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp   q3, a12, q0, q1");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp   q4, a12, q3, q2");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp   q5, a12, q2, q3");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp   q6, a12, q4, q5");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp   q7, a12, q5, q4");
    asm volatile("   ee.vmulas.u16.qacc         q6, q7");
    asm volatile("   ee.vmulas.u16.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202 * 8;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u16.qacc.ldbc.incp has %i errors\n", errors);

// ip...
    int qup_shift = 3;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip.qup   q0, a12, 16, q1, q2, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip.qup   q1, a12, 16, q1, q2, q6, q7");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip.qup   q2, a12, 16, q1, q0, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip.qup   q3, a12, 16, q0, q1, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip.qup   q4, a12, 16, q3, q2, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip.qup   q5, a12, 16, q2, q3, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip.qup   q6, a12, 16, q4, q5, q1, q0");
    asm volatile("   ee.vmulas.s8.qacc.ld.ip.qup   q7, a12, 16, q5, q4, q0, q1");
    asm volatile("   ee.vmulas.s8.qacc         q6, q7");
    asm volatile("   ee.vmulas.s8.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x02 * 0x02 * 8;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s8.qacc.ld.ip,qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip.qup   q0, a12, 16, q1, q2, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip.qup   q1, a12, 16, q1, q2, q6, q7");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip.qup   q2, a12, 16, q1, q0, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip.qup   q3, a12, 16, q0, q1, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip.qup   q4, a12, 16, q3, q2, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip.qup   q5, a12, 16, q2, q3, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip.qup   q6, a12, 16, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.u8.qacc.ld.ip.qup   q7, a12, 16, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.u8.qacc         q6, q7");
    asm volatile("   ee.vmulas.u8.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x02 * 0x02 * 8;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.u20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.u20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u8.qacc.ld.ip.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip.qup   q0, a12, 16, q1, q2, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip.qup   q1, a12, 16, q1, q2, q6, q7");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip.qup   q2, a12, 16, q1, q0, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip.qup   q3, a12, 16, q0, q1, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip.qup   q4, a12, 16, q3, q2, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip.qup   q5, a12, 16, q2, q3, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip.qup   q6, a12, 16, q4, q5, q1, q1");
    asm volatile("   ee.vmulas.s16.qacc.ld.ip.qup   q7, a12, 16, q5, q4, q0, q0");
    asm volatile("   ee.vmulas.s16.qacc         q6, q7");
    asm volatile("   ee.vmulas.s16.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202 * 8;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s16.qacc.ld.ip.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip.qup   q0, a12, 16, q1, q2, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip.qup   q1, a12, 16, q1, q2, q6, q7");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip.qup   q2, a12, 16, q1, q0, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip.qup   q3, a12, 16, q0, q1, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip.qup   q4, a12, 16, q3, q2, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip.qup   q5, a12, 16, q2, q3, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip.qup   q6, a12, 16, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.u16.qacc.ld.ip.qup   q7, a12, 16, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.u16.qacc         q6, q7");
    asm volatile("   ee.vmulas.u16.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202 * 8;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u16.qacc.ld.ip.qup has %i errors\n", errors);

// xp ...
    xp_update = 16;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a11, %0":: "a"(xp_update));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp.qup   q0, a12, a11, q1, q2, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp.qup   q1, a12, a11, q1, q2, q6, q7");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp.qup   q2, a12, a11, q1, q0, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp.qup   q3, a12, a11, q0, q1, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp.qup   q4, a12, a11, q3, q2, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp.qup   q5, a12, a11, q2, q3, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp.qup   q6, a12, a11, q4, q5, q1, q0");
    asm volatile("   ee.vmulas.s8.qacc.ld.xp.qup   q7, a12, a11, q5, q4, q0, q1");
    asm volatile("   ee.vmulas.s8.qacc         q6, q7");
    asm volatile("   ee.vmulas.s8.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x02 * 0x02 * 8;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s8.qacc.ld.xp.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a11, %0":: "a"(xp_update));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp.qup   q0, a12, a11, q1, q2, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp.qup   q1, a12, a11, q1, q2, q6, q7");
    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp.qup   q2, a12, a11, q1, q0, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp.qup   q3, a12, a11, q0, q1, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp.qup   q4, a12, a11, q3, q2, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp.qup   q5, a12, a11, q2, q3, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp.qup   q6, a12, a11, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.u8.qacc.ld.xp.qup   q7, a12, a11, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.u8.qacc         q6, q7");
    asm volatile("   ee.vmulas.u8.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x02 * 0x02 * 8;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.u20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.u20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u8.qacc.ld.xp.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a11, %0":: "a"(xp_update));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp.qup   q0, a12, a11, q1, q2, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp.qup   q1, a12, a11, q1, q2, q6, q7");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp.qup   q2, a12, a11, q1, q0, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp.qup   q3, a12, a11, q0, q1, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp.qup   q4, a12, a11, q3, q2, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp.qup   q5, a12, a11, q2, q3, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp.qup   q6, a12, a11, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.s16.qacc.ld.xp.qup   q7, a12, a11, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.s16.qacc         q6, q7");
    asm volatile("   ee.vmulas.s16.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202 * 8;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s16.qacc.ld.xp.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));
    asm("   mov      a11, %0":: "a"(xp_update));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp.qup   q0, a12, a11, q1, q2, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp.qup   q1, a12, a11, q1, q2, q6, q7");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp.qup   q2, a12, a11, q1, q0, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp.qup   q3, a12, a11, q0, q1, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp.qup   q4, a12, a11, q3, q2, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp.qup   q5, a12, a11, q2, q3, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp.qup   q6, a12, a11, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.u16.qacc.ld.xp.qup   q7, a12, a11, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.u16.qacc         q6, q7");
    asm volatile("   ee.vmulas.u16.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202 * 8;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u16.qacc.ld.xp.qup has %i errors\n", errors);

// ldbc...

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp.qup   q0, a12, q1, q2, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp.qup   q1, a12, q1, q2, q6, q7");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp.qup   q2, a12, q1, q0, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp.qup   q3, a12, q0, q1, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp.qup   q4, a12, q3, q2, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp.qup   q5, a12, q2, q3, q6, q7");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp.qup   q6, a12, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.s8.qacc.ldbc.incp.qup   q7, a12, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.s8.qacc         q6, q7");
    asm volatile("   ee.vmulas.s8.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x02 * 0x02 * 8;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s8.qacc.ldbc.incp.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp.qup   q0, a12, q1, q2, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp.qup   q1, a12, q1, q2, q6, q7");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp.qup   q2, a12, q1, q0, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp.qup   q3, a12, q0, q1, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp.qup   q4, a12, q3, q2, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp.qup   q5, a12, q2, q3, q6, q7");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp.qup   q6, a12, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.u8.qacc.ldbc.incp.qup   q7, a12, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.u8.qacc         q6, q7");
    asm volatile("   ee.vmulas.u8.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x02 * 0x02 * 8;
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.u20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.u20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u8.qacc.ldbc.incp.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp.qup   q0, a12, q1, q2, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp.qup   q1, a12, q1, q2, q6, q7");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp.qup   q2, a12, q1, q0, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp.qup   q3, a12, q0, q1, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp.qup   q4, a12, q3, q2, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp.qup   q5, a12, q2, q3, q6, q7");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp.qup   q6, a12, q4, q5, q0, q1");
    asm volatile("   ee.vmulas.s16.qacc.ldbc.incp.qup   q7, a12, q5, q4, q1, q0");
    asm volatile("   ee.vmulas.s16.qacc         q6, q7");
    asm volatile("   ee.vmulas.s16.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202 * 8;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.s16.qacc.ldbc.incp.qup has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp.qup   q0, a12, q1, q2, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp.qup   q1, a12, q1, q2, q6, q7");
    asm volatile("  ee.zero.qacc");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp.qup   q2, a12, q1, q0, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp.qup   q3, a12, q0, q1, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp.qup   q4, a12, q3, q2, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp.qup   q5, a12, q2, q3, q6, q7");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp.qup   q6, a12, q4, q5, q1, q0");
    asm volatile("   ee.vmulas.u16.qacc.ldbc.incp.qup   q7, a12, q5, q4, q0, q1");
    asm volatile("   ee.vmulas.u16.qacc         q6, q7");
    asm volatile("   ee.vmulas.u16.qacc         q7, q6");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 0x202 * 0x202 * 8;
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.u40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.u40[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vmulas.u16.qacc.ldbc.incp.qup has %i errors\n", errors);
}

void test_translate_vsmulas_qacc_s3()
{
    for (int i = 0; i < 512; i++) {
        data_x[i] = 1;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }
    uint8_t* ptr_u8w = (uint8_t*)data_w;
    int errors = 0;

    int sar_shift = 0;

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.vsmulas.s8.qacc  q1, q2, 0");
    asm volatile("   ee.vsmulas.s8.qacc  q3, q4, 1");
    asm volatile("   ee.vsmulas.s8.qacc  q5, q6, 2");
    asm volatile("   ee.vsmulas.s8.qacc  q7, q0, 3");
    asm volatile("   ee.vsmulas.s8.qacc  q1, q2, 4");
    asm volatile("   ee.vsmulas.s8.qacc  q3, q4, 5");
    asm volatile("   ee.vsmulas.s8.qacc  q5, q6, 6");
    asm volatile("   ee.vsmulas.s8.qacc  q7, q0, 7");
    asm volatile("   ee.vsmulas.s8.qacc  q1, q2, 8");
    asm volatile("   ee.vsmulas.s8.qacc  q3, q4, 9");
    asm volatile("   ee.vsmulas.s8.qacc  q5, q6, 10");
    asm volatile("   ee.vsmulas.s8.qacc  q7, q0, 11");
    asm volatile("   ee.vsmulas.s8.qacc  q1, q2, 12");
    asm volatile("   ee.vsmulas.s8.qacc  q3, q4, 13");
    asm volatile("   ee.vsmulas.s8.qacc  q5, q6, 14");
    asm volatile("   ee.vsmulas.s8.qacc  q7, q0, 15");

    read_qacc_reg(ptr_u8w);
    QACC_reg q_req_l;
    QACC_reg q_req_h;

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    uint64_t expected_value;
    expected_value = 4 * 4;

    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vsmulas.s8.qacc has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.vsmulas.s16.qacc  q1, q2, 0");
    asm volatile("   ee.vsmulas.s16.qacc  q3, q4, 1");
    asm volatile("   ee.vsmulas.s16.qacc  q5, q6, 2");
    asm volatile("   ee.vsmulas.s16.qacc  q7, q0, 3");
    asm volatile("   ee.vsmulas.s16.qacc  q1, q2, 4");
    asm volatile("   ee.vsmulas.s16.qacc  q3, q4, 5");
    asm volatile("   ee.vsmulas.s16.qacc  q5, q6, 6");
    asm volatile("   ee.vsmulas.s16.qacc  q7, q0, 7");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = (0x101 * 0x101) * 8;

    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }

    printf("ee.vsmulas.s16.qacc has %i errors\n", errors);
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_y));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q0, a12, q1, q2, 0");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q1, a12, q3, q4, 1");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q2, a12, q5, q6, 2");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q3, a12, q7, q0, 3");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q0, a12, q1, q2, 4");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q1, a12, q3, q4, 5");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q2, a12, q5, q6, 6");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q3, a12, q7, q0, 7");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q0, a12, q1, q2, 8");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q1, a12, q3, q4, 9");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q2, a12, q5, q6, 10");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q3, a12, q7, q0, 11");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q0, a12, q1, q2, 12");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q1, a12, q3, q4, 13");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q2, a12, q5, q6, 14");
    asm volatile("   ee.vsmulas.s8.qacc.ld.incp  q3, a12, q7, q0, 15");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = 4 * 4 * 2;

    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_l.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 8; i++) {
        if (expected_value != q_req_h.s20[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vsmulas.s8.qaccld.incp has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(data_x));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.vsmulas.s16.qacc.ld.incp  q0, a12, q1, q2, 0");
    asm volatile("   ee.vsmulas.s16.qacc.ld.incp  q1, a12, q3, q4, 1");
    asm volatile("   ee.vsmulas.s16.qacc.ld.incp  q2, a12, q5, q6, 2");
    asm volatile("   ee.vsmulas.s16.qacc.ld.incp  q3, a12, q7, q0, 3");
    asm volatile("   ee.vsmulas.s16.qacc.ld.incp  q0, a12, q1, q2, 4");
    asm volatile("   ee.vsmulas.s16.qacc.ld.incp  q1, a12, q3, q4, 5");
    asm volatile("   ee.vsmulas.s16.qacc.ld.incp  q2, a12, q5, q6, 6");
    asm volatile("   ee.vsmulas.s16.qacc.ld.incp  q3, a12, q7, q0, 7");

    read_qacc_reg(ptr_u8w);

    load_qacc(&ptr_u8w[0], &q_req_l);
    load_qacc(&ptr_u8w[20], &q_req_h);

    expected_value = (0x101 * 0x101) * 8;

    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_l.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_l.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (expected_value != q_req_h.s40[i]) {
            printf("error at value %12.12llx expected %12.12llx in line: %i, in file %s\n", (uint64_t)q_req_h.s20[i], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
    }
    printf("ee.vsmulas.s16.qacc.ld.incp has %i errors\n", errors);
}

void test_translate_srcmb_qacc_s3()
{
    for (int i = 0; i < 512; i++) {
        data_x[i] = 1;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    uint16_t* ptr_u16y = (uint16_t*)data_y;
    int errors = 0;

    int sar_shift = 0;
    int shift_value = 0;

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.vsmulas.s8.qacc  q1, q2, 0");
    asm volatile("   ee.vsmulas.s8.qacc  q3, q4, 1");
    asm volatile("   ee.vsmulas.s8.qacc  q5, q6, 2");
    asm volatile("   ee.vsmulas.s8.qacc  q7, q0, 3");
    asm volatile("   ee.vsmulas.s8.qacc  q1, q2, 4");
    asm volatile("   ee.vsmulas.s8.qacc  q3, q4, 5");
    asm volatile("   ee.vsmulas.s8.qacc  q5, q6, 6");
    asm volatile("   ee.vsmulas.s8.qacc  q7, q0, 7");
    asm volatile("   ee.vsmulas.s8.qacc  q1, q2, 8");
    asm volatile("   ee.vsmulas.s8.qacc  q3, q4, 9");
    asm volatile("   ee.vsmulas.s8.qacc  q5, q6, 10");
    asm volatile("   ee.vsmulas.s8.qacc  q7, q0, 11");
    asm volatile("   ee.vsmulas.s8.qacc  q1, q2, 12");
    asm volatile("   ee.vsmulas.s8.qacc  q3, q4, 13");
    asm volatile("   ee.vsmulas.s8.qacc  q5, q6, 14");
    asm volatile("   ee.vsmulas.s8.qacc  q7, q0, 15");

    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s8.qacc  q0, a12, 0");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s8.qacc  q1, a12, 1");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s8.qacc  q2, a12, 0");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s8.qacc  q3, a12, 1");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s8.qacc  q4, a12, 0");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s8.qacc  q5, a12, 1");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s8.qacc  q6, a12, 0");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s8.qacc  q7, a12, 1");

    print_qacc(1);

    int64_t expected_value;
    expected_value = 0x10;

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        if (expected_value != ptr_u8y[0]) {
            printf("error at value %4.4x expected %12.12llx in line: %i, in file %s\n", ptr_u8y[0], (uint64_t)expected_value, __LINE__, __FILE__);
            errors++;
        }
        expected_value = expected_value >> 1;
    }
    printf("ee.srcmb.s8.qacc has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.zero.qacc");
    asm volatile("   ee.vsmulas.s16.qacc  q1, q2, 0");
    asm volatile("   ee.vsmulas.s16.qacc  q3, q4, 1");
    asm volatile("   ee.vsmulas.s16.qacc  q5, q6, 2");
    asm volatile("   ee.vsmulas.s16.qacc  q7, q0, 3");
    asm volatile("   ee.vsmulas.s16.qacc  q1, q2, 4");
    asm volatile("   ee.vsmulas.s16.qacc  q3, q4, 5");
    asm volatile("   ee.vsmulas.s16.qacc  q5, q6, 6");
    asm volatile("   ee.vsmulas.s16.qacc  q7, q0, 7");

    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s16.qacc  q0, a12, 0");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s16.qacc  q1, a12, 1");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s16.qacc  q2, a12, 0");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s16.qacc  q3, a12, 1");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s16.qacc  q4, a12, 0");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s16.qacc  q5, a12, 1");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s16.qacc  q6, a12, 0");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.srcmb.s16.qacc  q7, a12, 1");

    print_qacc(2);

    expected_value = (0x101 * 0x101) * 8;
    int64_t curr_expected_value = expected_value;
    for (int i = 0; i < 8; i++) {
        curr_expected_value = expected_value;
        if (curr_expected_value > 0x007fff) {
            curr_expected_value = 0x007fff;
        }
        if (curr_expected_value < -0x7fff) {
            curr_expected_value = -0x7fff;
        }
        read_q_reg(i, &data_y[0]);
        // print_qn(i);

        if (curr_expected_value != ptr_u16y[0]) {
            printf("error at value %4.4x expected %12.12llx in line: %i, in file %s\n", ptr_u16y[0], (uint64_t)curr_expected_value, __LINE__, __FILE__);
            errors++;
        }
        expected_value = expected_value >> 1;
    }
    printf("ee.srcmb.s16.qacc has %i errors\n", errors);
}

void test_translate_vprelu_s3()
{
    for (int i = 0; i < 512; i++) {
        data_x[i] = -32 + i;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }
    uint8_t* ptr_u8y = (uint8_t*)data_y;

    int errors = 0;

    int sar_shift = 0;
    int shift_value = 0;

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.vprelu.s8  q0, q1, q2, a12");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.vprelu.s8  q3, q4, q5, a12");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.vprelu.s8  q5, q6, q7, a12");

    const uint8_t expected_values_s8[] = {
        0x00, 0xf8, 0xf2, 0xec, 0xe8, 0xe4, 0xe2, 0xe0, 0xe0, 0xe0, 0xe2, 0xe4, 0xe8, 0xec, 0xf2, 0xf8,
        0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff,
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
        0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
        0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
        0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
        0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
        0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vprelu.s8 has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.vprelu.s16  q0, q1, q2, a12");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.vprelu.s16  q3, q4, q5, a12");
    shift_value = 1;
    asm("   mov      a12, %0":: "a"(shift_value));
    asm volatile("   ee.vprelu.s16  q5, q6, q7, a12");

    const uint8_t expected_values_s16[] = {
        0x00, 0xf8, 0xf2, 0xde, 0xe8, 0xcd, 0xe2, 0xc4, 0xe0, 0xc3, 0xe2, 0xca, 0xe8, 0xd9, 0xf2, 0xf0
        , 0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff
        , 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f
        , 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f
        , 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f
        , 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f
        , 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f
        , 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s16[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s16[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vprelu.s16 has %i errors\n", errors);
}

void test_translate_vrelu_s3()
{
    for (int i = 0; i < 512; i++) {
        data_x[i] = -32 + i;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    int errors = 0;

    int sar_shift = 0;
    int shift_value = 0;
    int ax_value = 8;

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    shift_value = 2;
    asm("   mov      a12, %0":: "a"(shift_value));
    ax_value = 1;
    asm("   mov      a11, %0":: "a"(ax_value));
    asm volatile("   ee.vrelu.s8  q0, a11, a12");
    asm volatile("   ee.vrelu.s8  q1, a11, a12");
    asm volatile("   ee.vrelu.s8  q2, a11, a12");
    asm volatile("   ee.vrelu.s8  q3, a11, a12");
    asm volatile("   ee.vrelu.s8  q4, a11, a12");
    asm volatile("   ee.vrelu.s8  q5, a11, a12");
    asm volatile("   ee.vrelu.s8  q6, a11, a12");
    asm volatile("   ee.vrelu.s8  q7, a11, a12");

    const uint8_t expected_values_s8[] = {
        0xf8, 0xf8, 0xf8, 0xf8, 0xf9, 0xf9, 0xf9, 0xf9, 0xfa, 0xfa, 0xfa, 0xfa, 0xfb, 0xfb, 0xfb, 0xfb
        , 0xfc, 0xfc, 0xfc, 0xfc, 0xfd, 0xfd, 0xfd, 0xfd, 0xfe, 0xfe, 0xfe, 0xfe, 0xff, 0xff, 0xff, 0xff
        , 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f
        , 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f
        , 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f
        , 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f
        , 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f
        , 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vrelu.s8 has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    shift_value = 2;
    asm("   mov      a12, %0":: "a"(shift_value));
    ax_value = 1;
    asm("   mov      a11, %0":: "a"(ax_value));
    asm volatile("   ee.vrelu.s16  q0, a11, a12");
    asm volatile("   ee.vrelu.s16  q1, a11, a12");
    asm volatile("   ee.vrelu.s16  q2, a11, a12");
    asm volatile("   ee.vrelu.s16  q3, a11, a12");
    asm volatile("   ee.vrelu.s16  q4, a11, a12");
    asm volatile("   ee.vrelu.s16  q5, a11, a12");
    asm volatile("   ee.vrelu.s16  q6, a11, a12");
    asm volatile("   ee.vrelu.s16  q7, a11, a12");

    const uint8_t expected_values_s16[] = {
        0x78, 0xf8, 0xf8, 0xf8, 0x79, 0xf9, 0xf9, 0xf9, 0x7a, 0xfa, 0xfa, 0xfa, 0x7b, 0xfb, 0xfb, 0xfb
        , 0x7c, 0xfc, 0xfc, 0xfc, 0x7d, 0xfd, 0xfd, 0xfd, 0x7e, 0xfe, 0xfe, 0xfe, 0x7f, 0xff, 0xff, 0xff
        , 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f
        , 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f
        , 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f
        , 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f
        , 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f
        , 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s16[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s16[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vrelu.s16 has %i errors\n", errors);
}

void test_translate_vmax_s3()
{
    for (int i = 0; i < 512; i++) {
        data_x[i] = -32 + i;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }
    int8_t* ptr_s8x = (int8_t*)data_x;
    uint8_t* ptr_u8x = (uint8_t*)data_x;
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    uint8_t* ptr_u8z = (uint8_t*)data_z;
    int errors = 0;

    int sar_shift = 0;
    int shift_value = 0;

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vmax.s8  q0, q1, q2");
    asm volatile("   ee.vmax.s8  q1, q2, q3");
    asm volatile("   ee.vmax.s8  q2, q3, q4");
    asm volatile("   ee.vmax.s8  q3, q4, q5");
    asm volatile("   ee.vmax.s8  q4, q5, q6");
    asm volatile("   ee.vmax.s8  q5, q6, q7");
    asm volatile("   ee.vmax.s8  q6, q7, q0");
    asm volatile("   ee.vmax.s8  q7, q0, q1");

    const uint8_t expected_values_s8[] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
        0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
        0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f,
        0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
        0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f,
        0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f,
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmax.s8 has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vmax.s16  q0, q1, q2");
    asm volatile("   ee.vmax.s16  q1, q2, q3");
    asm volatile("   ee.vmax.s16  q2, q3, q4");
    asm volatile("   ee.vmax.s16  q3, q4, q5");
    asm volatile("   ee.vmax.s16  q4, q5, q6");
    asm volatile("   ee.vmax.s16  q5, q6, q7");
    asm volatile("   ee.vmax.s16  q6, q7, q0");
    asm volatile("   ee.vmax.s16  q7, q0, q1");

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmax.s16 has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vmax.s32  q0, q1, q2");
    asm volatile("   ee.vmax.s32  q1, q2, q3");
    asm volatile("   ee.vmax.s32  q2, q3, q4");
    asm volatile("   ee.vmax.s32  q3, q4, q5");
    asm volatile("   ee.vmax.s32  q4, q5, q6");
    asm volatile("   ee.vmax.s32  q5, q6, q7");
    asm volatile("   ee.vmax.s32  q6, q7, q0");
    asm volatile("   ee.vmax.s32  q7, q0, q1");

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmax.s32 has %i errors\n", errors);

// ld.incp ....
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(ptr_s8x));

    asm volatile("   ee.vmax.s8.ld.incp  q5, a12, q0, q1, q2");
    asm volatile("   ee.vmax.s8.ld.incp  q6, a12, q1, q2, q3");
    asm volatile("   ee.vmax.s8.ld.incp  q7, a12, q2, q3, q4");

    for (int i = 0; i < 3; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        read_q_reg(i + 5, &data_y[0]);
        // print_qn(i+5);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8x[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8x[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmax.s8.ld.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(ptr_s8x));

    asm volatile("   ee.vmax.s16.ld.incp  q5, a12, q0, q1, q2");
    asm volatile("   ee.vmax.s16.ld.incp  q6, a12, q1, q2, q3");
    asm volatile("   ee.vmax.s16.ld.incp  q7, a12, q2, q3, q4");

    for (int i = 0; i < 3; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        read_q_reg(i + 5, &data_y[0]);
        // print_qn(i+5);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8x[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8x[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmax.s16.ld.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(ptr_s8x));

    asm volatile("   ee.vmax.s32.ld.incp  q5, a12, q0, q1, q2");
    asm volatile("   ee.vmax.s32.ld.incp  q6, a12, q1, q2, q3");
    asm volatile("   ee.vmax.s32.ld.incp  q7, a12, q2, q3, q4");

    for (int i = 0; i < 3; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        read_q_reg(i + 5, &data_y[0]);
        // print_qn(i+5);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8x[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8x[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmax.s32.ld.incp has %i errors\n", errors);

// st.incp ....
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    asm("   mov       a12, %0":: "a"(ptr_u8z));
    asm volatile("   ee.vmax.s8.st.incp  q5, a12, q0, q1, q2");
    asm volatile("   ee.vmax.s8.st.incp  q6, a12, q1, q2, q3");
    asm volatile("   ee.vmax.s8.st.incp  q7, a12, q2, q3, q4");

    for (int i = 0; i < 3; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        read_q_reg(i + 5, &data_y[0]);
        // print_qn(i+5);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8z[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8z[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmax.s8.st.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    asm("   mov      a12, %0":: "a"(ptr_u8z));
    asm volatile("   ee.vmax.s16.st.incp  q5, a12, q0, q1, q2");
    asm volatile("   ee.vmax.s16.st.incp  q6, a12, q1, q2, q3");
    asm volatile("   ee.vmax.s16.st.incp  q7, a12, q2, q3, q4");

    for (int i = 0; i < 3; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        read_q_reg(i + 5, &data_y[0]);
        // print_qn(i+5);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8z[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8z[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmax.s16.ld.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    asm("   mov      a12, %0":: "a"(ptr_u8z));
    asm volatile("   ee.vmax.s32.st.incp  q5, a12, q0, q1, q2");
    asm volatile("   ee.vmax.s32.st.incp  q6, a12, q1, q2, q3");
    asm volatile("   ee.vmax.s32.st.incp  q7, a12, q2, q3, q4");

    for (int i = 0; i < 3; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        read_q_reg(i + 5, &data_y[0]);
        // print_qn(i+5);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8z[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8z[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmax.s32.ld.incp has %i errors\n", errors);
}

void test_translate_vmin_s3()
{
    int8_t* ptr_s8x = (int8_t*)data_x;
    uint8_t* ptr_u8x = (uint8_t*)data_x;
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    uint8_t* ptr_u8z = (uint8_t*)data_z;
    int32_t* ptr_s32x = (int32_t*)data_x;

    int errors = 0;

    for (int i = 0; i < 256; i++) {
        ptr_s32x[i] = -32 + i;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }

    int sar_shift = 0;
    int shift_value = 0;

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vmin.s8  q0, q1, q2");
    asm volatile("   ee.vmin.s8  q1, q2, q3");
    asm volatile("   ee.vmin.s8  q2, q3, q4");
    asm volatile("   ee.vmin.s8  q3, q4, q5");
    asm volatile("   ee.vmin.s8  q4, q5, q6");
    asm volatile("   ee.vmin.s8  q5, q6, q7");
    asm volatile("   ee.vmin.s8  q6, q7, q0");
    asm volatile("   ee.vmin.s8  q7, q0, q1");

    const uint8_t expected_values_s8[] = {
        0xe4, 0xff, 0xff, 0xff, 0xe5, 0xff, 0xff, 0xff, 0xe6, 0xff, 0xff, 0xff, 0xe7, 0xff, 0xff, 0xff,
        0xe8, 0xff, 0xff, 0xff, 0xe9, 0xff, 0xff, 0xff, 0xea, 0xff, 0xff, 0xff, 0xeb, 0xff, 0xff, 0xff,
        0xec, 0xff, 0xff, 0xff, 0xed, 0xff, 0xff, 0xff, 0xee, 0xff, 0xff, 0xff, 0xef, 0xff, 0xff, 0xff,
        0xf0, 0xff, 0xff, 0xff, 0xf1, 0xff, 0xff, 0xff, 0xf2, 0xff, 0xff, 0xff, 0xf3, 0xff, 0xff, 0xff,
        0xf4, 0xff, 0xff, 0xff, 0xf5, 0xff, 0xff, 0xff, 0xf6, 0xff, 0xff, 0xff, 0xf7, 0xff, 0xff, 0xff,
        0xf8, 0xff, 0xff, 0xff, 0xf9, 0xff, 0xff, 0xff, 0xfa, 0xff, 0xff, 0xff, 0xfb, 0xff, 0xff, 0xff,
        0xe4, 0xff, 0xff, 0xff, 0xe5, 0xff, 0xff, 0xff, 0xe6, 0xff, 0xff, 0xff, 0xe7, 0xff, 0xff, 0xff,
        0xe4, 0xff, 0xff, 0xff, 0xe5, 0xff, 0xff, 0xff, 0xe6, 0xff, 0xff, 0xff, 0xe7, 0xff, 0xff, 0xff,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmin.s8 has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vmin.s16  q0, q1, q2");
    asm volatile("   ee.vmin.s16  q1, q2, q3");
    asm volatile("   ee.vmin.s16  q2, q3, q4");
    asm volatile("   ee.vmin.s16  q3, q4, q5");
    asm volatile("   ee.vmin.s16  q4, q5, q6");
    asm volatile("   ee.vmin.s16  q5, q6, q7");
    asm volatile("   ee.vmin.s16  q6, q7, q0");
    asm volatile("   ee.vmin.s16  q7, q0, q1");

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmin.s16 has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vmin.s32  q0, q1, q2");
    asm volatile("   ee.vmin.s32  q1, q2, q3");
    asm volatile("   ee.vmin.s32  q2, q3, q4");
    asm volatile("   ee.vmin.s32  q3, q4, q5");
    asm volatile("   ee.vmin.s32  q4, q5, q6");
    asm volatile("   ee.vmin.s32  q5, q6, q7");
    asm volatile("   ee.vmin.s32  q6, q7, q0");
    asm volatile("   ee.vmin.s32  q7, q0, q1");

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmin.s32 has %i errors\n", errors);

// ld.incp ....
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(ptr_s8x));

    asm volatile("   ee.vmin.s8.ld.incp  q5, a12, q0, q1, q2");
    asm volatile("   ee.vmin.s8.ld.incp  q6, a12, q1, q2, q3");
    asm volatile("   ee.vmin.s8.ld.incp  q7, a12, q2, q3, q4");

    for (int i = 0; i < 3; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        read_q_reg(i + 5, &data_y[0]);
        // print_qn(i+5);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8x[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8x[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmin.s8.ld.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(ptr_s8x));

    asm volatile("   ee.vmin.s16.ld.incp  q5, a12, q0, q1, q2");
    asm volatile("   ee.vmin.s16.ld.incp  q6, a12, q1, q2, q3");
    asm volatile("   ee.vmin.s16.ld.incp  q7, a12, q2, q3, q4");

    for (int i = 0; i < 3; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        read_q_reg(i + 5, &data_y[0]);
        // print_qn(i+5);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8x[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8x[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmin.s16.ld.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(ptr_s8x));

    asm volatile("   ee.vmin.s32.ld.incp  q5, a12, q0, q1, q2");
    asm volatile("   ee.vmin.s32.ld.incp  q6, a12, q1, q2, q3");
    asm volatile("   ee.vmin.s32.ld.incp  q7, a12, q2, q3, q4");

    for (int i = 0; i < 3; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        read_q_reg(i + 5, &data_y[0]);
        // print_qn(i+5);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8x[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8x[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmin.s32.ld.incp has %i errors\n", errors);

// st.incp ....
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    asm("   mov       a12, %0":: "a"(ptr_u8z));
    asm volatile("   ee.vmin.s8.st.incp  q5, a12, q0, q1, q2");
    asm volatile("   ee.vmin.s8.st.incp  q6, a12, q1, q2, q3");
    asm volatile("   ee.vmin.s8.st.incp  q7, a12, q2, q3, q4");

    for (int i = 0; i < 3; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        read_q_reg(i + 5, &data_y[0]);
        // print_qn(i+5);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8z[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8z[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmin.s8.st.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    asm("   mov      a12, %0":: "a"(ptr_u8z));
    asm volatile("   ee.vmin.s16.st.incp  q5, a12, q0, q1, q2");
    asm volatile("   ee.vmin.s16.st.incp  q6, a12, q1, q2, q3");
    asm volatile("   ee.vmin.s16.st.incp  q7, a12, q2, q3, q4");

    for (int i = 0; i < 3; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        read_q_reg(i + 5, &data_y[0]);
        // print_qn(i+5);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8z[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8z[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmin.s16.ld.incp has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    asm("   mov      a12, %0":: "a"(ptr_u8z));
    asm volatile("   ee.vmin.s32.st.incp  q5, a12, q0, q1, q2");
    asm volatile("   ee.vmin.s32.st.incp  q6, a12, q1, q2, q3");
    asm volatile("   ee.vmin.s32.st.incp  q7, a12, q2, q3, q4");

    for (int i = 0; i < 3; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        read_q_reg(i + 5, &data_y[0]);
        // print_qn(i+5);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8z[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8z[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vmin.s32.ld.incp has %i errors\n", errors);
}

void test_translate_vcmp_eq_s3()
{
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    int32_t* ptr_s32x = (int32_t*)data_x;

    int errors = 0;

    for (int i = 0; i < 256; i++) {
        ptr_s32x[i] = -8 + i;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }

    int sar_shift = 0;
    int shift_value = 0;

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vcmp.eq.s8  q0, q1, q2");
    asm volatile("   ee.vcmp.eq.s8  q1, q2, q3");
    asm volatile("   ee.vcmp.eq.s8  q2, q3, q4");
    asm volatile("   ee.vcmp.eq.s8  q3, q4, q5");
    asm volatile("   ee.vcmp.eq.s8  q4, q5, q6");
    asm volatile("   ee.vcmp.eq.s8  q5, q6, q7");
    asm volatile("   ee.vcmp.eq.s8  q6, q7, q0");
    asm volatile("   ee.vcmp.eq.s8  q7, q0, q1");

    const uint8_t expected_values_s8_eq[] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff,
        0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff,
        0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff,
        0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff,
        0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff,
        0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff,
        0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8_eq[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8_eq[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vcmp.eq.s8 has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vcmp.eq.s16  q0, q1, q2");
    asm volatile("   ee.vcmp.eq.s16  q1, q2, q3");
    asm volatile("   ee.vcmp.eq.s16  q2, q3, q4");
    asm volatile("   ee.vcmp.eq.s16  q3, q4, q5");
    asm volatile("   ee.vcmp.eq.s16  q4, q5, q6");
    asm volatile("   ee.vcmp.eq.s16  q5, q6, q7");
    asm volatile("   ee.vcmp.eq.s16  q6, q7, q0");
    asm volatile("   ee.vcmp.eq.s16  q7, q0, q1");

    const uint8_t expected_values_s16_eq[] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff,
        0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff,
        0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff,
        0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff,
        0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff,
        0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff,
        0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s16_eq[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s16_eq[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vcmp.eq.s16 has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vcmp.eq.s32  q0, q1, q2");
    asm volatile("   ee.vcmp.eq.s32  q1, q2, q3");
    asm volatile("   ee.vcmp.eq.s32  q2, q3, q4");
    asm volatile("   ee.vcmp.eq.s32  q3, q4, q5");
    asm volatile("   ee.vcmp.eq.s32  q4, q5, q6");
    asm volatile("   ee.vcmp.eq.s32  q5, q6, q7");
    asm volatile("   ee.vcmp.eq.s32  q6, q7, q0");
    asm volatile("   ee.vcmp.eq.s32  q7, q0, q1");

    const uint8_t expected_values_s32_eq[] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s32_eq[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s32_eq[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vcmp.eq.s32 has %i errors\n", errors);
}

void test_translate_vcmp_lt_s3()
{
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    int32_t* ptr_s32x = (int32_t*)data_x;

    int errors = 0;

    for (int i = 0; i < 256; i++) {
        ptr_s32x[i] = -8 + i;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }

    int sar_shift = 0;
    int shift_value = 0;

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vcmp.lt.s8  q0, q1, q2");
    asm volatile("   ee.vcmp.lt.s8  q1, q2, q3");
    asm volatile("   ee.vcmp.lt.s8  q2, q3, q4");
    asm volatile("   ee.vcmp.lt.s8  q3, q4, q5");
    asm volatile("   ee.vcmp.lt.s8  q4, q5, q6");
    asm volatile("   ee.vcmp.lt.s8  q5, q6, q7");
    asm volatile("   ee.vcmp.lt.s8  q6, q7, q0");
    asm volatile("   ee.vcmp.lt.s8  q7, q0, q1");

    const uint8_t expected_values_s8_eq[] = {
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00,
        0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00,
        0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00,
        0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00,
        0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8_eq[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8_eq[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vcmp.lt.s8 has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vcmp.lt.s16  q0, q1, q2");
    asm volatile("   ee.vcmp.lt.s16  q1, q2, q3");
    asm volatile("   ee.vcmp.lt.s16  q2, q3, q4");
    asm volatile("   ee.vcmp.lt.s16  q3, q4, q5");
    asm volatile("   ee.vcmp.lt.s16  q4, q5, q6");
    asm volatile("   ee.vcmp.lt.s16  q5, q6, q7");
    asm volatile("   ee.vcmp.lt.s16  q6, q7, q0");
    asm volatile("   ee.vcmp.lt.s16  q7, q0, q1");

    const uint8_t expected_values_s16_eq[] = {
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00,
        0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00,
        0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00,
        0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00,
        0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s16_eq[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s16_eq[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vcmp.lt.s16 has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vcmp.lt.s32  q0, q1, q2");
    asm volatile("   ee.vcmp.lt.s32  q1, q2, q3");
    asm volatile("   ee.vcmp.lt.s32  q2, q3, q4");
    asm volatile("   ee.vcmp.lt.s32  q3, q4, q5");
    asm volatile("   ee.vcmp.lt.s32  q4, q5, q6");
    asm volatile("   ee.vcmp.lt.s32  q5, q6, q7");
    asm volatile("   ee.vcmp.lt.s32  q6, q7, q0");
    asm volatile("   ee.vcmp.lt.s32  q7, q0, q1");

    const uint8_t expected_values_s32_eq[] = {
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s32_eq[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s32_eq[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vcmp.lt.s32 has %i errors\n", errors);
}

void test_translate_vcmp_gt_s3()
{
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    int32_t* ptr_s32x = (int32_t*)data_x;

    int errors = 0;

    for (int i = 0; i < 256; i++) {
        ptr_s32x[i] = -8 + i;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }

    int sar_shift = 0;
    int shift_value = 0;

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vcmp.gt.s8  q0, q1, q2");
    asm volatile("   ee.vcmp.gt.s8  q1, q2, q3");
    asm volatile("   ee.vcmp.gt.s8  q2, q3, q4");
    asm volatile("   ee.vcmp.gt.s8  q3, q4, q5");
    asm volatile("   ee.vcmp.gt.s8  q4, q5, q6");
    asm volatile("   ee.vcmp.gt.s8  q5, q6, q7");
    asm volatile("   ee.vcmp.gt.s8  q6, q7, q0");
    asm volatile("   ee.vcmp.gt.s8  q7, q0, q1");

    const uint8_t expected_values_s8_eq[] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8_eq[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8_eq[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vcmp.gt.s8 has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vcmp.gt.s16  q0, q1, q2");
    asm volatile("   ee.vcmp.gt.s16  q1, q2, q3");
    asm volatile("   ee.vcmp.gt.s16  q2, q3, q4");
    asm volatile("   ee.vcmp.gt.s16  q3, q4, q5");
    asm volatile("   ee.vcmp.gt.s16  q4, q5, q6");
    asm volatile("   ee.vcmp.gt.s16  q5, q6, q7");
    asm volatile("   ee.vcmp.gt.s16  q6, q7, q0");
    asm volatile("   ee.vcmp.gt.s16  q7, q0, q1");

    const uint8_t expected_values_s16_eq[] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s16_eq[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s16_eq[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vcmp.gt.s16 has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.vcmp.gt.s32  q0, q1, q2");
    asm volatile("   ee.vcmp.gt.s32  q1, q2, q3");
    asm volatile("   ee.vcmp.gt.s32  q2, q3, q4");
    asm volatile("   ee.vcmp.gt.s32  q3, q4, q5");
    asm volatile("   ee.vcmp.gt.s32  q4, q5, q6");
    asm volatile("   ee.vcmp.gt.s32  q5, q6, q7");
    asm volatile("   ee.vcmp.gt.s32  q6, q7, q0");
    asm volatile("   ee.vcmp.gt.s32  q7, q0, q1");

    const uint8_t expected_values_s32_eq[] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s32_eq[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s32_eq[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vcmp.gt.s32 has %i errors\n", errors);
}

void test_translate_bw_logic_s3()
{
    int8_t* ptr_s8x = (int8_t*)data_x;
    uint8_t* ptr_u8y = (uint8_t*)data_y;

    int errors = 0;

    for (int i = 0; i < 1024; i++) {
        ptr_s8x[i] = -32 + i;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }

    int sar_shift = 0;
    int shift_value = 0;

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.orq  q0, q1, q2");
    asm volatile("   ee.orq  q1, q2, q3");
    asm volatile("   ee.orq  q2, q3, q4");
    asm volatile("   ee.orq  q3, q4, q5");
    asm volatile("   ee.orq  q4, q5, q6");
    asm volatile("   ee.orq  q5, q6, q7");
    asm volatile("   ee.orq  q6, q7, q0");
    asm volatile("   ee.orq  q7, q0, q1");

    const uint8_t expected_values_s8_or[] = {
        0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff,
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
        0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f,
        0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f,
        0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x7b, 0x7c, 0x7d, 0x7e, 0x7f,
        0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f,
        0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff,
        0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8_or[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8_or[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.orq has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.xorq  q0, q1, q2");
    asm volatile("   ee.xorq  q1, q2, q3");
    asm volatile("   ee.xorq  q2, q3, q4");
    asm volatile("   ee.xorq  q3, q4, q5");
    asm volatile("   ee.xorq  q4, q5, q6");
    asm volatile("   ee.xorq  q5, q6, q7");
    asm volatile("   ee.xorq  q6, q7, q0");
    asm volatile("   ee.xorq  q7, q0, q1");

    const uint8_t expected_values_s8_xor[] = {
        0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0, 0xf0,
        0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
        0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30,
        0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
        0x70, 0x70, 0x70, 0x70, 0x70, 0x70, 0x70, 0x70, 0x70, 0x70, 0x70, 0x70, 0x70, 0x70, 0x70, 0x70,
        0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
        0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xab, 0xac, 0xad, 0xae, 0xaf,
        0xe0, 0xe0, 0xe0, 0xe0, 0xe0, 0xe0, 0xe0, 0xe0, 0xe0, 0xe0, 0xe0, 0xe0, 0xe0, 0xe0, 0xe0, 0xe0,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8_xor[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8_xor[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.xorq has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.andq  q0, q1, q2");
    asm volatile("   ee.andq  q1, q2, q3");
    asm volatile("   ee.andq  q2, q3, q4");
    asm volatile("   ee.andq  q3, q4, q5");
    asm volatile("   ee.andq  q4, q5, q6");
    asm volatile("   ee.andq  q5, q6, q7");
    asm volatile("   ee.andq  q6, q7, q0");
    asm volatile("   ee.andq  q7, q0, q1");

    const uint8_t expected_values_s8_and[] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
        0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
        0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8_and[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8_and[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.andq has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    shift_value = 0;
    asm("   mov      a12, %0":: "a"(shift_value));

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm volatile("   ee.notq  q0, q1");
    asm volatile("   ee.notq  q1, q2");
    asm volatile("   ee.notq  q2, q3");
    asm volatile("   ee.notq  q3, q4");
    asm volatile("   ee.notq  q4, q5");
    asm volatile("   ee.notq  q5, q6");
    asm volatile("   ee.notq  q6, q7");
    asm volatile("   ee.notq  q7, q0");

    const uint8_t expected_values_s8_not[] = {
        0x0f, 0x0e, 0x0d, 0x0c, 0x0b, 0x0a, 0x09, 0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, 0x00,
        0xff, 0xfe, 0xfd, 0xfc, 0xfb, 0xfa, 0xf9, 0xf8, 0xf7, 0xf6, 0xf5, 0xf4, 0xf3, 0xf2, 0xf1, 0xf0,
        0xef, 0xee, 0xed, 0xec, 0xeb, 0xea, 0xe9, 0xe8, 0xe7, 0xe6, 0xe5, 0xe4, 0xe3, 0xe2, 0xe1, 0xe0,
        0xdf, 0xde, 0xdd, 0xdc, 0xdb, 0xda, 0xd9, 0xd8, 0xd7, 0xd6, 0xd5, 0xd4, 0xd3, 0xd2, 0xd1, 0xd0,
        0xcf, 0xce, 0xcd, 0xcc, 0xcb, 0xca, 0xc9, 0xc8, 0xc7, 0xc6, 0xc5, 0xc4, 0xc3, 0xc2, 0xc1, 0xc0,
        0xbf, 0xbe, 0xbd, 0xbc, 0xbb, 0xba, 0xb9, 0xb8, 0xb7, 0xb6, 0xb5, 0xb4, 0xb3, 0xb2, 0xb1, 0xb0,
        0xaf, 0xae, 0xad, 0xac, 0xab, 0xaa, 0xa9, 0xa8, 0xa7, 0xa6, 0xa5, 0xa4, 0xa3, 0xa2, 0xa1, 0xa0,
        0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_s8_not[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_s8_not[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.notq has %i errors\n", errors);
}

void translate_src_q_s3()
{
    int8_t* ptr_s8x = (int8_t*)data_x;
    uint8_t* ptr_u8x = (uint8_t*)data_x;
    uint8_t* ptr_u8y = (uint8_t*)data_y;

    int errors = 0;

    for (int i = 0; i < 1024; i++) {
        ptr_s8x[i] = i + 1;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    int qup_shift = 3;
    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");

    asm("   ee.src.q    q0, q1, q2");
    asm("   ee.src.q    q1, q2, q3");
    asm("   ee.src.q    q2, q3, q4");
    asm("   ee.src.q    q3, q4, q5");
    asm("   ee.src.q    q4, q5, q6");
    asm("   ee.src.q    q5, q6, q7");

    for (int i = 0; i < 6; i++) {
        read_q_reg(i, ptr_u8y);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8x[i * 16 + m + 3 + 16] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8x[i * 16 + m + 3 + 16], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.src.q has %i errors\n", errors);

    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");

    asm("   ee.src.q.qup    q0, q1, q2");
    asm("   ee.src.q.qup    q1, q2, q3");
    asm("   ee.src.q.qup    q2, q3, q4");
    asm("   ee.src.q.qup    q3, q4, q5");
    asm("   ee.src.q.qup    q4, q5, q6");
    asm("   ee.src.q.qup    q5, q6, q7");

    for (int i = 0; i < 4; i++) {
        read_q_reg(i, ptr_u8y);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8x[i * 16 + m + qup_shift + 32 + qup_shift] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8x[i * 16 + m + qup_shift + 32 + qup_shift], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.src.q.qup has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    for (int i = 4; i < 8; i++) {
        write_q_reg(i, &data_z[i * 16]);
    }

    qup_shift = 3;
    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");
    asm("   mov      a12, %0":: "a"(&ptr_s8x[4*16]));

    asm("   ee.src.q          q0, q1, q2");
    asm("   ee.src.q.ld.ip    q4, a12, 16, q1, q2");
    asm("   ee.src.q.ld.ip    q5, a12, 16, q2, q3");
    asm("   ee.src.q.ld.ip    q6, a12, 16, q3, q4");
    asm("   ee.src.q.ld.ip    q7, a12, 16, q4, q5");
    asm("   ee.src.q          q5, q6, q7");

    for (int i = 2; i < 5; i++) {
        read_q_reg(i, ptr_u8y);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8x[i * 16 + m + qup_shift] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8x[i * 16 + m + qup_shift + 16], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.src.q.ld.ip has %i errors\n", errors);
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    for (int i = 4; i < 8; i++) {
        write_q_reg(i, &data_z[i * 16]);
    }

    qup_shift = 3;
    int xp_update = 16;

    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");
    asm("   mov      a12, %0":: "a"(&ptr_s8x[4*16]));
    asm("   mov      a11, %0":: "a"(xp_update));

    asm("   ee.src.q          q0, q1, q2");
    asm("   ee.src.q.ld.xp    q4, a12, a11, q1, q2");
    asm("   ee.src.q.ld.xp    q5, a12, a11, q2, q3");
    asm("   ee.src.q.ld.xp    q6, a12, a11, q3, q4");
    asm("   ee.src.q.ld.xp    q7, a12, a11, q4, q5");
    asm("   ee.src.q          q5, q6, q7");

    for (int i = 2; i < 5; i++) {
        read_q_reg(i, ptr_u8y);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8x[i * 16 + m + qup_shift] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8x[i * 16 + m + qup_shift + 16], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.src.q.ld.xp has %i errors\n", errors);
}

void test_translate_sxci_2q_s3()
{
    int8_t* ptr_s8x = (int8_t*)data_x;
    uint8_t* ptr_u8x = (uint8_t*)data_x;
    uint8_t* ptr_u8y = (uint8_t*)data_y;

    int errors = 0;
    int curr_shift = 3;

    for (int i = 0; i < 1024; i++) {
        ptr_s8x[i] = i + 1;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm("   ee.slci.2q    q1, q0, 3");
    asm("   ee.slci.2q    q3, q2, 3");
    asm("   ee.slci.2q    q5, q4, 3");
    asm("   ee.slci.2q    q7, q6, 3");

    for (int i = 0; i < 4; i++) {
        read_q_reg(i * 2 + 0, ptr_u8y);
        read_q_reg(i * 2 + 1, &ptr_u8y[16]);
        // print_qn(i*2 + 0);
        // print_qn(i*2 + 1);
        for (int m = 0; m < (32 - (curr_shift + 1)); m++) {
            if (ptr_u8y[(curr_shift + 1) + m] != ptr_u8x[32 * i + m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[(curr_shift + 1) + m], ptr_u8x[32 * i + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.slci.2q has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    asm("   ee.srci.2q    q1, q0, 3");
    asm("   ee.srci.2q    q3, q2, 3");
    asm("   ee.srci.2q    q5, q4, 3");
    asm("   ee.srci.2q    q7, q6, 3");

    for (int i = 0; i < 4; i++) {
        read_q_reg(i * 2 + 0, ptr_u8y);
        read_q_reg(i * 2 + 1, &ptr_u8y[16]);
        // print_qn(i*2 + 0);
        // print_qn(i*2 + 1);
        for (int m = 0; m < (32 - (curr_shift + 1)); m++) {
            if (ptr_u8y[m] != ptr_u8x[32 * i + m + (curr_shift + 1)]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8x[32 * i + m + (curr_shift + 1)], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.srci.2q has %i errors\n", errors);
}

void test_translate_sxcxxp_2q_s3()
{
    uint8_t* ptr_u8y = (uint8_t*)data_y;

    int errors = 0;
    int curr_shift = 3;
    int shift_add = 0;

    uint8_t* ptr_u8x = (uint8_t*)data_x;
    for (int i = 0; i < 1024; i++) {
        data_x[i] = i + 1;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    curr_shift = 3;
    shift_add = 0;
    asm("   mov      a12, %0":: "a"(curr_shift));
    asm("   mov      a11, %0":: "a"(shift_add));

    asm("   ee.slcxxp.2q    q1, q0, a12, a11");
    asm("   ee.slcxxp.2q    q3, q2, a12, a11");
    asm("   ee.slcxxp.2q    q5, q4, a12, a11");
    asm("   ee.slcxxp.2q    q7, q6, a12, a11");

    for (int i = 0; i < 4; i++) {
        read_q_reg(i * 2 + 0, data_y);
        read_q_reg(i * 2 + 1, &data_y[16]);
        // print_qn(i*2 + 0);
        // print_qn(i*2 + 1);
        for (int m = 0; m < (32 - (3 + 1)); m++) {
            if (ptr_u8y[(3 + 1) + m] != ptr_u8x[32 * i + m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[(3 + 1) + m], ptr_u8x[32 * i + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.slcxxp.2q has %i errors\n", errors);

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    curr_shift = 3;
    shift_add = 0;
    asm("   mov      a12, %0":: "a"(curr_shift));
    asm("   mov      a11, %0":: "a"(shift_add));

    asm("   ee.srcxxp.2q    q1, q0, a12, a11");
    asm("   ee.srcxxp.2q    q3, q2, a12, a11");
    asm("   ee.srcxxp.2q    q5, q4, a12, a11");
    asm("   ee.srcxxp.2q    q7, q6, a12, a11");

    for (int i = 0; i < 4; i++) {
        read_q_reg(i * 2 + 0, data_y);
        read_q_reg(i * 2 + 1, &data_y[16]);
        // print_qn(i*2 + 0);
        // print_qn(i*2 + 1);
        for (int m = 0; m < (32 - (curr_shift + 1)); m++) {
            if (ptr_u8y[m] != ptr_u8x[32 * i + m + (curr_shift + 1)]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8x[32 * i + m + (curr_shift + 1)], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.srcxxp.2q has %i errors\n", errors);
}

void test_translate_srcq_128_st_s3()
{

    int8_t* ptr_s8x = (int8_t*)data_x;
    int8_t* ptr_s8z = (int8_t*)data_z;

    int errors = 0;

    for (int i = 0; i < 16; i++) {
        ptr_s8x[i] = 3;
        data_y[i] = 2;
        data_z[i] = i + 1;
    }
    for (int m = 0 ; m < 4 ; m++) {
        for (int i = 0; i < 32; i++) {
            ptr_s8x[32 * m + i] = i + 1;
        }
    }

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    int qup_shift = 3;
    asm("   mov      a4, %0":: "a"(qup_shift));
    asm("   wur      a4, sar_byte");
    asm("   mov      a12, %0":: "a"(ptr_s8z));

    asm("   ee.srcq.128.st.incp    q0, q1, a12");
    asm("   ee.srcq.128.st.incp    q2, q3, a12");
    asm("   ee.srcq.128.st.incp    q4, q5, a12");
    asm("   ee.srcq.128.st.incp    q6, q7, a12");

    for (int m = 0; m < 4; m++) {
        for (int i = 0; i < 16; i++) {
            int expected_value = (i + 1 + qup_shift);
            if (ptr_s8z[16 * m + i] != expected_value) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_s8z[16 * m + i], expected_value, __LINE__, __FILE__);
                errors++;
            }
        }
        // printf("Data[%i] = ", m);
        // for (int i = 0; i < 16; i++)
        // {
        //     printf(" %2.2x,", ptr_s8z[16*m + i]);
        // }
        // printf("\n");
    }
    printf("ee.srcq.128.st.incp has %i errors\n", errors);
}

void test_translate_vsx32_s3()
{

    int* ptr_s32x = (int*)data_x;
    int* ptr_s32y = (int*)data_y;
    int errors = 0;

    for (int i = 0; i < 4 * 8; i++) {
        ptr_s32x[i] = (i + 1) << 4;
    }
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    int sar_shift = 3;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    asm("   ee.vsr.32    q4, q0");
    asm("   ee.vsr.32    q5, q1");
    asm("   ee.vsr.32    q6, q2");
    asm("   ee.vsr.32    q7, q3");

    for (int m = 0; m < 4; m++) {
        read_q_reg(m + 4, ptr_s32y);
        // print_qn(m + 4);
        for (int i = 0; i < 4; i++) {
            int expected_value = ((4 * m + i + 1) << 4) >> 3;
            if (ptr_s32y[i] != expected_value) {
                printf("error at value %8.8x expected %8.8x in line: %i, in file %s\n", ptr_s32y[i], expected_value, __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vsr.32 has %i errors\n", errors);

    sar_shift = 3;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    asm("   ee.vsl.32    q4, q0");
    asm("   ee.vsl.32    q5, q1");
    asm("   ee.vsl.32    q6, q2");
    asm("   ee.vsl.32    q7, q3");

    errors = 0;
    for (int m = 0; m < 4; m++) {
        read_q_reg(m + 4, ptr_s32y);
        // print_qn(m + 4);
        for (int i = 0; i < 4; i++) {
            int expected_value = ((4 * m + i + 1) << 4) << 3;
            if (ptr_s32y[i] != expected_value) {
                printf("error at value %8.8x expected %8.8x in line: %i, in file %s\n", ptr_s32y[i], expected_value, __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.vsl.32 has %i errors\n", errors);
}

void test_translate_r2bf_s3()
{
    int16_t* ptr_s16x = (int16_t*)data_x;
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    int errors = 0;

    for (int i = 0; i < 8 * 8; i++) {
        ptr_s16x[i] = 1 + i;
    }
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    int sar_shift = 3;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");

    asm("   ee.fft.r2bf.s16    q0, q1, q4, q5, 0");
    asm("   ee.fft.r2bf.s16    q2, q3, q6, q7, 1");

    const uint8_t expected_values[] = {
        0x46, 0x00, 0x48, 0x00, 0x4a, 0x00, 0x4c, 0x00, 0xfc, 0xff, 0xfc, 0xff, 0xfc, 0xff, 0xfc, 0xff,
        0x56, 0x00, 0x58, 0x00, 0x5a, 0x00, 0x5c, 0x00, 0xfc, 0xff, 0xfc, 0xff, 0xfc, 0xff, 0xfc, 0xff,
        0x64, 0x00, 0x66, 0x00, 0x6c, 0x00, 0x6e, 0x00, 0xfe, 0xff, 0xfe, 0xff, 0xfe, 0xff, 0xfe, 0xff,
        0x74, 0x00, 0x76, 0x00, 0x7c, 0x00, 0x7e, 0x00, 0xfe, 0xff, 0xfe, 0xff, 0xfe, 0xff, 0xfe, 0xff,
    };

    for (int i = 0; i < 4; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.fft.r2bf.s16 has %i errors\n", errors);
}

void test_translate_fft_cmul_ld_s3()
{
    int16_t* ptr_s16x = (int16_t*)data_x;
    int16_t* ptr_s16y = (int16_t*)data_y;
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    int errors = 0;

    for (int i = 0; i < 8 * 8; i++) {
        ptr_s16x[i] = 1 + i;
        ptr_s16y[i] = -i - 10;
    }
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    int sar_shift = 3;
    int q_update = 16;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(ptr_s16y));
    asm("   mov      a13, %0":: "a"(q_update));

    asm("   ee.fft.cmul.s16.ld.xp    q0, a12, a13, q2, q3, q4, 0");
    asm("   ee.fft.cmul.s16.ld.xp    q1, a12, a13, q5, q6, q7, 1");
    asm("   ee.fft.cmul.s16.ld.xp    q0, a12, a13, q3, q4, q2, 2");
    asm("   ee.fft.cmul.s16.ld.xp    q1, a12, a13, q6, q7, q5, 3");
    asm("   ee.fft.cmul.s16.ld.xp    q0, a12, a13, q4, q2, q3, 4");
    asm("   ee.fft.cmul.s16.ld.xp    q1, a12, a13, q7, q5, q6, 5");

    const uint8_t expected_values[] = {
        0xd6, 0xff, 0xd5, 0xff, 0xd4, 0xff, 0xd3, 0xff, 0xd2, 0xff, 0xd1, 0xff, 0xd0, 0xff, 0xcf, 0xff,
        0xce, 0xff, 0xcd, 0xff, 0xcc, 0xff, 0xcb, 0xff, 0xca, 0xff, 0xc9, 0xff, 0xc8, 0xff, 0xc7, 0xff,
        0xd5, 0x00, 0x01, 0x00, 0x13, 0x00, 0x14, 0x00, 0x15, 0x00, 0x16, 0x00, 0x17, 0x00, 0x18, 0x00,
        0x19, 0x00, 0x1a, 0x00, 0xad, 0x00, 0xfe, 0xff, 0x1d, 0x00, 0x1e, 0x00, 0x1f, 0x00, 0x20, 0x00,
        0x21, 0x00, 0x22, 0x00, 0x23, 0x00, 0x24, 0x00, 0x9e, 0x00, 0x01, 0x00, 0x27, 0x00, 0x28, 0x00,
        0xf2, 0xff, 0xc7, 0x02, 0x2b, 0x00, 0x2c, 0x00, 0x2d, 0x00, 0x2e, 0x00, 0x2f, 0x00, 0x30, 0x00,
        0x31, 0x00, 0x32, 0x00, 0xf3, 0xff, 0x87, 0x02, 0x35, 0x00, 0x36, 0x00, 0x37, 0x00, 0x38, 0x00,
        0x39, 0x00, 0x3a, 0x00, 0x3b, 0x00, 0x3c, 0x00, 0xf3, 0xff, 0x60, 0x02, 0x3f, 0x00, 0x40, 0x00,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.fft.cmul.s16.ld.xp has %i errors\n", errors);
}

void test_translate_fft_ams_s16_ld_incp()
{
    int16_t* ptr_s16x = (int16_t*)data_x;
    int16_t* ptr_s16y = (int16_t*)data_y;
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    int errors = 0;

    for (int i = 0; i < 8 * 8; i++) {
        ptr_s16x[i] = 1 + i;
        ptr_s16y[i] = -i - 10;
    }
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    int sar_shift = 3;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(ptr_s16y));

    asm("   ee.fft.ams.s16.ld.incp    q0, a12, q2, q3, q4, q5, q6, 0");
    asm("   ee.fft.ams.s16.ld.incp    q1, a12, q4, q5, q6, q7, q6, 1");

    const uint8_t expected_values[] = {
        0xf6, 0xff, 0xf5, 0xff, 0xf4, 0xff, 0xf3, 0xff, 0xf2, 0xff, 0xf1, 0xff, 0xf0, 0xff, 0xef, 0xff,
        0xee, 0xff, 0xed, 0xff, 0xec, 0xff, 0xeb, 0xff, 0xea, 0xff, 0xe9, 0xff, 0xe8, 0xff, 0xe7, 0xff,
        0x11, 0x00, 0x12, 0x00, 0x13, 0xfe, 0xc2, 0x01, 0x15, 0x00, 0x16, 0x00, 0x17, 0x00, 0x18, 0x00,
        0x19, 0x00, 0x1a, 0x00, 0x89, 0x02, 0xd2, 0x01, 0x1d, 0x00, 0x1e, 0x00, 0x1f, 0x00, 0x20, 0x00,
        0x21, 0x00, 0x22, 0x00, 0x13, 0x03, 0xf6, 0x02, 0x25, 0x00, 0x26, 0x00, 0x27, 0x00, 0x28, 0x00,
        0x29, 0x00, 0x2a, 0x00, 0xc9, 0xfd, 0x06, 0x03, 0x2d, 0x00, 0x2e, 0x00, 0x2f, 0x00, 0x30, 0x00,
        0x31, 0x00, 0x32, 0x00, 0x33, 0x00, 0x34, 0x00, 0x35, 0x00, 0x36, 0x00, 0x37, 0x00, 0x38, 0x00,
        0x39, 0x00, 0x3a, 0x00, 0x3b, 0x00, 0x3c, 0x00, 0x3d, 0x00, 0x3e, 0x00, 0x3f, 0x00, 0x40, 0x00,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.fft.ams.s16.ld.incp has %i errors\n", errors);
}

void test_translate_fft_ams_s16_ld_incp_uaup()
{

    int16_t* ptr_s16x = (int16_t*)data_x;
    int16_t* ptr_s16y = (int16_t*)data_y;
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    int errors = 0;

    for (int i = 0; i < 8 * 8; i++) {
        ptr_s16x[i] = 1 + i;
        ptr_s16y[i] = -i - 10;
    }
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }

    int sar_shift = 3;
    int q_update = 3;
    asm("   mov      a4, %0":: "a"(q_update));
    asm("   wur      a4, sar_byte");
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(ptr_s16y));

    asm("   ee.fft.ams.s16.ld.incp.uaup    q0, a12, q2, q3, q4, q5, q6, 0");
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    asm("   mov      a12, %0":: "a"(ptr_s16y));
    asm("   ee.fft.ams.s16.ld.incp.uaup    q0, a12, q2, q3, q4, q5, q6, 0");
    asm("   ee.fft.ams.s16.ld.incp.uaup    q1, a12, q4, q5, q6, q7, q6, 1");

    const uint8_t expected_values[] = {
        0xff, 0xf4, 0xff, 0xf3, 0xff, 0xf2, 0xff, 0xf1, 0xff, 0xf0, 0xff, 0xef, 0xff, 0xf6, 0xff, 0xf5,
        0xff, 0xf4, 0xff, 0xf3, 0xff, 0xf2, 0xff, 0xf1, 0xff, 0xf0, 0xff, 0xef, 0xff, 0xee, 0xff, 0xed,
        0x3e, 0xfe, 0x97, 0x01, 0x13, 0x00, 0x14, 0x00, 0x15, 0x00, 0x16, 0x00, 0x17, 0x00, 0x18, 0x00,
        0x56, 0x02, 0xa7, 0x01, 0x1b, 0x00, 0x1c, 0x00, 0x1d, 0x00, 0x1e, 0x00, 0x1f, 0x00, 0x20, 0x00,
        0xdc, 0x02, 0xbf, 0x02, 0x23, 0x00, 0x24, 0x00, 0x25, 0x00, 0x26, 0x00, 0x27, 0x00, 0x28, 0x00,
        0xf8, 0xfd, 0xcf, 0x02, 0x2b, 0x00, 0x2c, 0x00, 0x2d, 0x00, 0x2e, 0x00, 0x2f, 0x00, 0x30, 0x00,
        0x31, 0x00, 0x32, 0x00, 0x33, 0x00, 0x34, 0x00, 0x35, 0x00, 0x36, 0x00, 0x37, 0x00, 0x38, 0x00,
        0x39, 0x00, 0x3a, 0x00, 0x3b, 0x00, 0x3c, 0x00, 0x3d, 0x00, 0x3e, 0x00, 0x3f, 0x00, 0x40, 0x00,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values[i * 16 + m] != ptr_u8y[m]) {
                // printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.fft.ams.s16.ld.incp.uaup has %i errors\n", errors);
}

void test_translate_fft_ams_s16_ld_decp()
{
    int16_t* ptr_s16x = (int16_t*)data_x;
    int16_t* ptr_s16y = (int16_t*)data_y;
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    int errors = 0;

    for (int i = 0; i < 512; i++) {
        ptr_s16x[i] = 1 + i;
        ptr_s16y[i] = -i - 10;
    }
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    ptr_s16y = (int16_t*)&data_y[256];
    int sar_shift = 3;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(ptr_s16y));

    asm("   ee.fft.ams.s16.ld.r32.decp   q0, a12, q2, q3, q4, q5, q6, 0");
    asm("   ee.fft.ams.s16.ld.r32.decp   q1, a12, q4, q5, q6, q7, q6, 1");

    const uint8_t expected_values[] = {
        0x70, 0xff, 0x6f, 0xff, 0x72, 0xff, 0x71, 0xff, 0x74, 0xff, 0x73, 0xff, 0x76, 0xff, 0x75, 0xff,
        0x78, 0xff, 0x77, 0xff, 0x7a, 0xff, 0x79, 0xff, 0x7c, 0xff, 0x7b, 0xff, 0x7e, 0xff, 0x7d, 0xff,
        0x11, 0x00, 0x12, 0x00, 0x13, 0x00, 0x14, 0x00, 0xe6, 0xfd, 0xee, 0x01, 0x17, 0x00, 0x18, 0x00,
        0x19, 0x00, 0x1a, 0x00, 0x1b, 0x00, 0x1c, 0x00, 0xbe, 0x02, 0xfe, 0x01, 0x1f, 0x00, 0x20, 0x00,
        0x21, 0x00, 0x22, 0x00, 0x23, 0x00, 0x24, 0x00, 0x4c, 0x03, 0x2e, 0x03, 0x27, 0x00, 0x28, 0x00,
        0x29, 0x00, 0x2a, 0x00, 0x2b, 0x00, 0x2c, 0x00, 0x98, 0xfd, 0x3e, 0x03, 0x2f, 0x00, 0x30, 0x00,
        0x31, 0x00, 0x32, 0x00, 0x33, 0x00, 0x34, 0x00, 0x35, 0x00, 0x36, 0x00, 0x37, 0x00, 0x38, 0x00,
        0x39, 0x00, 0x3a, 0x00, 0x3b, 0x00, 0x3c, 0x00, 0x3d, 0x00, 0x3e, 0x00, 0x3f, 0x00, 0x40, 0x00,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.fft.ams.s16.ld.r32.decp has %i errors\n", errors);
}

void test_translate_r2bf_st_s3()
{
    int16_t* ptr_s16x = (int16_t*)data_x;
    int16_t* ptr_s16y = (int16_t*)data_y;
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    uint8_t* ptr_u8z = (uint8_t*)data_z;
    int errors = 0;

    for (int i = 0; i < 512; i++) {
        ptr_s16x[i] = 1 + i * 2;
        ptr_s16y[i] = -i - 10;
    }
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    ptr_s16y = (int16_t*)&data_y[256];
    int sar_shift = 3;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(ptr_u8z));

    asm("   ee.fft.r2bf.s16.st.incp   q0, q1, q2, a12, 0");
    asm("   ee.fft.r2bf.s16.st.incp   q1, q2, q3, a12, 1");
    asm("   ee.fft.r2bf.s16.st.incp   q2, q3, q4, a12, 2");
    asm("   ee.fft.r2bf.s16.st.incp   q3, q4, q5, a12, 3");
    asm("   ee.fft.r2bf.s16.st.incp   q4, q5, q6, a12, 0");
    asm("   ee.fft.r2bf.s16.st.incp   q5, q6, q7, a12, 1");

    const uint8_t expected_values_q[] = {
        0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff,
        0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff,
        0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff,
        0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff,
        0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff,
        0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff, 0xf0, 0xff,
        0x61, 0x00, 0x63, 0x00, 0x65, 0x00, 0x67, 0x00, 0x69, 0x00, 0x6b, 0x00, 0x6d, 0x00, 0x6f, 0x00,
        0x71, 0x00, 0x73, 0x00, 0x75, 0x00, 0x77, 0x00, 0x79, 0x00, 0x7b, 0x00, 0x7d, 0x00, 0x7f, 0x00,
    };

    const uint8_t expected_values_mem[] = {
        0x32, 0x00, 0x36, 0x00, 0x3a, 0x00, 0x3e, 0x00, 0x42, 0x00, 0x46, 0x00, 0x4a, 0x00, 0x4e, 0x00,
        0x29, 0x00, 0x2b, 0x00, 0x2d, 0x00, 0x2f, 0x00, 0x31, 0x00, 0x33, 0x00, 0x35, 0x00, 0x37, 0x00,
        0x1c, 0x00, 0x1d, 0x00, 0x1e, 0x00, 0x1f, 0x00, 0x20, 0x00, 0x21, 0x00, 0x22, 0x00, 0x23, 0x00,
        0x12, 0x00, 0x12, 0x00, 0x13, 0x00, 0x13, 0x00, 0x14, 0x00, 0x14, 0x00, 0x15, 0x00, 0x15, 0x00,
        0xb2, 0x00, 0xb6, 0x00, 0xba, 0x00, 0xbe, 0x00, 0xc2, 0x00, 0xc6, 0x00, 0xca, 0x00, 0xce, 0x00,
        0x69, 0x00, 0x6b, 0x00, 0x6d, 0x00, 0x6f, 0x00, 0x71, 0x00, 0x73, 0x00, 0x75, 0x00, 0x77, 0x00,
        0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, 0x6f, 0x70,
        0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x7b, 0x7c, 0x7d, 0x7e, 0x7f, 0x80,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_q[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_q[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    ptr_u8z = (uint8_t*)data_z;
    for (int i = 0; i < 8; i++) {
        // printf("Data[%i] = ", i);
        for (int m = 0; m < 16; m++) {
            // printf(" 0x%2.2x,", ptr_u8z[16*i + m]);
            if (expected_values_mem[i * 16 + m] != ptr_u8z[16 * i + m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8z[16 * i + m], expected_values_mem[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
        // printf("\n");
    }
    printf("ee.fft.r2bf.s16.st.incp has %i errors\n", errors);
}

void test_translate_fft_cmul_st_s3()
{
    int16_t* ptr_s16x = (int16_t*)data_x;
    int16_t* ptr_s16y = (int16_t*)data_y;
    uint8_t* ptr_u8x = (uint8_t*)data_x;
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    uint8_t* ptr_u8z = (uint8_t*)data_z;
    int errors = 0;

    for (int i = 0; i < 512; i++) {
        ptr_s16x[i] = 1 + i * 2;
        ptr_s16y[i] = -i - 10;
    }
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    ptr_s16y = (int16_t*)&data_y[256];
    int sar_shift = 3;
    int xp_update = 16;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(ptr_u8z));
    asm("   mov      a11, %0":: "a"(xp_update));

    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 0, 0, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 1, 0, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 2, 0, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 3, 0, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 4, 0, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 5, 0, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 6, 0, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 7, 0, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 0, 1, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 1, 1, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 2, 1, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 3, 1, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 4, 1, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 5, 1, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 6, 1, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 7, 1, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 0, 2, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 1, 2, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 2, 2, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 3, 2, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 4, 2, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 5, 2, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 6, 2, 1");
    asm("   ee.fft.cmul.s16.st.xp   q0, q1, q2, a12, a11, 7, 2, 1");

    const uint8_t expected_values_mem[] = {
        0x21, 0x00, 0x23, 0x00, 0x25, 0x00, 0x27, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x09, 0x00, 0x04, 0x00,
        0x21, 0x00, 0x23, 0x00, 0x25, 0x00, 0x27, 0x00, 0x29, 0x00, 0x2b, 0x00, 0xfb, 0xff, 0x08, 0x00,
        0x21, 0x00, 0x23, 0x00, 0x25, 0x00, 0x27, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x21, 0x00, 0x04, 0x00,
        0x21, 0x00, 0x23, 0x00, 0x25, 0x00, 0x27, 0x00, 0x29, 0x00, 0x2b, 0x00, 0xf9, 0xff, 0x20, 0x00,
        0x21, 0x00, 0x23, 0x00, 0x25, 0x00, 0x27, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x41, 0x00, 0x04, 0x00,
        0x21, 0x00, 0x23, 0x00, 0x25, 0x00, 0x27, 0x00, 0x29, 0x00, 0x2b, 0x00, 0xf7, 0xff, 0x40, 0x00,
        0x21, 0x00, 0x23, 0x00, 0x25, 0x00, 0x27, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x69, 0x00, 0x04, 0x00,
        0x21, 0x00, 0x23, 0x00, 0x25, 0x00, 0x27, 0x00, 0x29, 0x00, 0x2b, 0x00, 0xf5, 0xff, 0x68, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x09, 0x00, 0x04, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x29, 0x00, 0x2b, 0x00, 0xfb, 0xff, 0x08, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x21, 0x00, 0x04, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x29, 0x00, 0x2b, 0x00, 0xf9, 0xff, 0x20, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x41, 0x00, 0x04, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x29, 0x00, 0x2b, 0x00, 0xf7, 0xff, 0x40, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x69, 0x00, 0x04, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x29, 0x00, 0x2b, 0x00, 0xf5, 0xff, 0x68, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x02, 0x00, 0x03, 0x00, 0x09, 0x00, 0x04, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x02, 0x00, 0x03, 0x00, 0xfb, 0xff, 0x08, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x02, 0x00, 0x03, 0x00, 0x21, 0x00, 0x04, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x02, 0x00, 0x03, 0x00, 0xf9, 0xff, 0x20, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x02, 0x00, 0x03, 0x00, 0x41, 0x00, 0x04, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x02, 0x00, 0x03, 0x00, 0xf7, 0xff, 0x40, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x02, 0x00, 0x03, 0x00, 0x69, 0x00, 0x04, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x29, 0x00, 0x2b, 0x00, 0x02, 0x00, 0x03, 0x00, 0xf5, 0xff, 0x68, 0x00,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (ptr_u8x[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], ptr_u8x[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    ptr_u8z = (uint8_t*)data_z;
    for (int i = 0; i < 3 * 8; i++) {
        // printf("Data[%i] = ", i);
        for (int m = 0; m < 16; m++) {
            // printf(" 0x%2.2x,", ptr_u8z[16*i + m]);
            if (expected_values_mem[i * 16 + m] != ptr_u8z[16 * i + m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8z[16 * i + m], expected_values_mem[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
        // printf("\n");
    }
    printf("ee.fft.cmul.s16.st.xp has %i errors\n", errors);
}

void test_translate_bitrev_s3()
{
    int16_t* ptr_s16x = (int16_t*)data_x;
    int16_t* ptr_s16y = (int16_t*)data_y;
    uint16_t* ptr_u16y = (uint16_t*)data_y;
    int errors = 0;

    for (int i = 0; i < 512; i++) {
        ptr_s16x[i] = i / 2;
        ptr_s16y[i] = 2;
    }

    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    ptr_s16y = (int16_t*)&data_y[3];
    int sar_shift = 3;
    int test_pos = 0xffff0000;
    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(test_pos));

    uint32_t fft_width = 6;
    asm("   mov      a12, %0":: "a"(test_pos));
    asm("   mov      a4, %0":: "a"(fft_width));
    asm("   wur      a4, fft_bit_width");
    asm("   ee.bitrev   q0, a12");
    asm("   mov      a12, %0":: "a"(test_pos));
    asm("   ee.bitrev   q1, a12");
    asm("   ee.bitrev   q2, a12");
    asm("   mov      a12, %0":: "a"(test_pos));
    asm("   ee.bitrev   q3, a12");
    asm("   ee.bitrev   q4, a12");
    asm("   ee.bitrev   q5, a12");
    asm("   ee.bitrev   q6, a12");
    asm("   ee.bitrev   q7, a12");

    const uint16_t expected_values[] = {
        0x0000, 0x0020, 0x0010, 0x0030, 0x0008, 0x0028, 0x0018, 0x0038,
        0x0000, 0x0020, 0x0010, 0x0030, 0x0008, 0x0028, 0x0018, 0x0038,
        0x0008, 0x0024, 0x0014, 0x0034, 0x000c, 0x002c, 0x001c, 0x003c,
        0x0000, 0x0020, 0x0010, 0x0030, 0x0008, 0x0028, 0x0018, 0x0038,
        0x0008, 0x0024, 0x0014, 0x0034, 0x000c, 0x002c, 0x001c, 0x003c,
        0x0010, 0x0022, 0x0012, 0x0032, 0x0014, 0x002a, 0x001a, 0x003a,
        0x0018, 0x0026, 0x001a, 0x0036, 0x001c, 0x002e, 0x001e, 0x003e,
        0x0020, 0x0021, 0x0022, 0x0031, 0x0024, 0x0029, 0x0026, 0x0039,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn_s16(i);
        for (int m = 0; m < 8; m++) {
            if (expected_values[i * 8 + m] != ptr_u16y[m]) {
                // printf("error at value %4.4x expected %4.4x in line: %i, in file %s\n", ptr_u16y[m], expected_values[i * 8 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    printf("ee.bitrev has %i errors\n", errors);

}

void test_translate_fft_ams_s16_st_incp(int check_value)
{
    int16_t* ptr_s16x = (int16_t*)data_x;
    int16_t* ptr_s16y = (int16_t*)data_y;
    uint8_t* ptr_u8y = (uint8_t*)data_y;
    uint8_t* ptr_u8z = (uint8_t*)data_z;
    int errors = 0;

    for (int i = 0; i < 512; i++) {
        ptr_s16x[i] = 1 + i * 2;
        ptr_s16y[i] = -i - 10;
    }
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    ptr_s16y = (int16_t*)&data_y[256];
    int sar_shift = 3;
    int test_value = 0xaa;

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    asm("   mov      a12, %0":: "a"(ptr_u8z));
    asm("   mov      a2, %0":: "a"(test_value));

    asm("   ee.fft.ams.s16.st.incp   q0, q1, a2, a12, q2, q3, q4, 0");
    asm("   ee.fft.ams.s16.st.incp   q1, q2, a2, a12, q3, q4, q5, 1");
    asm("   ee.fft.ams.s16.st.incp   q2, q3, a2, a12, q4, q5, q6, 0");
    asm("   ee.fft.ams.s16.st.incp   q3, q4, a2, a12, q5, q6, q7, 1");

    const uint8_t expected_values_q[] = {
        0x01, 0x00, 0x03, 0x00, 0x05, 0x00, 0x07, 0x00, 0x09, 0x00, 0x0b, 0x00, 0x0d, 0x00, 0x0f, 0x00,
        0x11, 0x00, 0x13, 0x00, 0x15, 0x00, 0x17, 0x00, 0x19, 0x00, 0x1b, 0x00, 0x43, 0x05, 0x94, 0x03,
        0x21, 0x00, 0x23, 0x00, 0x25, 0x00, 0x27, 0x00, 0x29, 0x00, 0x2b, 0x00, 0xae, 0xfa, 0x40, 0x07,
        0x31, 0x00, 0x33, 0x00, 0x35, 0x00, 0x37, 0x00, 0x39, 0x00, 0x3b, 0x00, 0xf3, 0x0a, 0x74, 0x08,
        0x41, 0x00, 0x43, 0x00, 0x45, 0x00, 0x47, 0x00, 0x49, 0x00, 0x4b, 0x00, 0xfe, 0xf4, 0xa0, 0x0d,
        0x51, 0x00, 0x53, 0x00, 0x55, 0x00, 0x57, 0x00, 0x59, 0x00, 0x5b, 0x00, 0x5d, 0x00, 0x5f, 0x00,
        0x61, 0x00, 0x63, 0x00, 0x65, 0x00, 0x67, 0x00, 0x69, 0x00, 0x6b, 0x00, 0x6d, 0x00, 0x6f, 0x00,
        0x71, 0x00, 0x73, 0x00, 0x75, 0x00, 0x77, 0x00, 0x79, 0x00, 0x7b, 0x00, 0x7d, 0x00, 0x7f, 0x00,
    };

    const uint8_t expected_values_mem[] = {
        0x55, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x04, 0x00, 0x05, 0x00,
        0x91, 0xfb, 0x74, 0x03, 0x11, 0x00, 0x13, 0x00, 0x15, 0x00, 0x17, 0x00, 0x19, 0x00, 0x1b, 0x00,
        0x33, 0x03, 0x90, 0x03, 0x10, 0x00, 0x11, 0x00, 0x12, 0x00, 0x13, 0x00, 0x14, 0x00, 0x15, 0x00,
        0x61, 0xf6, 0x54, 0x08, 0x31, 0x00, 0x33, 0x00, 0x35, 0x00, 0x37, 0x00, 0x39, 0x00, 0x3b, 0x00,
    };

    for (int i = 0; i < 8; i++) {
        read_q_reg(i, &data_y[0]);
        // print_qn(i);
        for (int m = 0; m < 16; m++) {
            if (expected_values_q[i * 16 + m] != ptr_u8y[m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8y[m], expected_values_q[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
    }
    ptr_u8z = (uint8_t*)data_z;
    for (int i = 0; i < 4; i++) {
        // printf("Data[%i] = ", i);
        for (int m = 0; m < 16; m++) {
            // printf(" 0x%2.2x,", ptr_u8z[16*i + m]);
            if (expected_values_mem[i * 16 + m] != ptr_u8z[16 * i + m]) {
                printf("error at value %2.2x expected %2.2x in line: %i, in file %s\n", ptr_u8z[16 * i + m], expected_values_mem[i * 16 + m], __LINE__, __FILE__);
                errors++;
            }
        }
        // printf("\n");
    }
    printf("ee.fft.ams.s16.st.incp has %i errors\n", errors);
}

void test_translate_fft_vst_decp_s3()
{
    uint16_t* ptr_u16x = (uint16_t*)data_x;
    uint16_t* ptr_u16y = (uint16_t*)data_y;
    int errors = 0;

    for (int i = 0; i < 512; i++) {
        ptr_u16x[i] = i;
        ptr_u16y[i] = -1;
    }
    for (int i = 0; i < 8; i++) {
        write_q_reg(i, &data_x[i * 16]);
    }
    ptr_u16y = (uint16_t*)&data_y[7 * 16];
    int sar_shift = 3;

    asm("   mov      a4, %0":: "a"(sar_shift));
    asm("   wsr      a4, sar");
    ptr_u16y = (uint16_t*)&data_y[7 * 16];
    asm("   mov      a12, %0":: "a"(ptr_u16y));

    asm("   ee.fft.vst.r32.decp      q7, a12, 0");
    asm("   ee.fft.vst.r32.decp      q6, a12, 0");
    asm("   ee.fft.vst.r32.decp      q5, a12, 0");
    asm("   ee.fft.vst.r32.decp      q4, a12, 0");
    asm("   ee.fft.vst.r32.decp      q3, a12, 0");
    asm("   ee.fft.vst.r32.decp      q2, a12, 0");
    asm("   ee.fft.vst.r32.decp      q1, a12, 0");
    asm("   ee.fft.vst.r32.decp      q0, a12, 0");

    const uint16_t expected_values_mem[] = {
        0x0006, 0x0007, 0x0004, 0x0005, 0x0002, 0x0003, 0x0000, 0x0001,
        0x000e, 0x000f, 0x000c, 0x000d, 0x000a, 0x000b, 0x0008, 0x0009,
        0x0016, 0x0017, 0x0014, 0x0015, 0x0012, 0x0013, 0x0010, 0x0011,
        0x001e, 0x001f, 0x001c, 0x001d, 0x001a, 0x001b, 0x0018, 0x0019,
        0x0026, 0x0027, 0x0024, 0x0025, 0x0022, 0x0023, 0x0020, 0x0021,
        0x002e, 0x002f, 0x002c, 0x002d, 0x002a, 0x002b, 0x0028, 0x0029,
        0x0036, 0x0037, 0x0034, 0x0035, 0x0032, 0x0033, 0x0030, 0x0031,
        0x003e, 0x003f, 0x003c, 0x003d, 0x003a, 0x003b, 0x0038, 0x0039,
    };

    ptr_u16y = (uint16_t*)data_y;
    for (int i = 0; i < 8; i++) {
        // printf("Data[%i] = ", i);
        for (int m = 0; m < 8; m++) {
            // printf(" 0x%4.4x,", ptr_u16y[8*i + m]);
            if (expected_values_mem[i * 8 + m] != ptr_u16y[8 * i + m]) {
                printf("error at value %4.4x expected %4.4x in line: %i, in file %s\n", ptr_u16y[8 * i + m], expected_values_mem[i * 8 + m], __LINE__, __FILE__);
                errors++;
            }
        }
        // printf("\n");
    }
    printf("ee.fft.vst.r32.decp has %i errors\n", errors);
}

void test_translate_wr_mask_gpio_out_s3(unsigned int result_check)
{
    uint32_t ax_value = 0x33;
    uint32_t as_value = 0x55;

    asm("   mov      a10, %0":: "a"(ax_value));
    asm("   mov      a11, %0":: "a"(as_value));

    asm("   ee.wr_mask_gpio_out      a11, a10");
    asm("   ee.set_bit_gpio_out      0xff");
    asm("   ee.clr_bit_gpio_out      0x55");
    asm("   ee.get_gpio_in           a11");
    asm("   mov      %0, a11" :: "a"(result_check));

    // not printing result_check, since GPIOs are not emulated in QEMU
    // printf("ee.xxx_gpio_xxx has %i gpio\n", result_check);
    (void) result_check;
}

void test_stq(int temp)
{
    for (int i = 0; i < 512; i++) {
        data_x[i] = i;
    }

    uint32_t* ax_value = (uint32_t*)data_x;
    printf("temp=%i\n", temp);
    asm("   mov      a12, %0":: "a"(ax_value));
    uint32_t a12_value;
    asm("   mov      %0, a12": "=a"(a12_value));
    printf("temp new = %8.8x\n", (unsigned int)(a12_value - (uint32_t)data_x));
    asm("   ld.qr    q0, a12, 16");
    asm("   ld.qr    q1, a12, 32");

    print_qn(0);
    print_qn(1);

    asm("   mov      %0, a12": "=a"(a12_value));
    printf("temp ld.qr = %8.8x\n", (unsigned int)(a12_value - (uint32_t)data_x));

}

void test_ld_accx_ip()
{
    int errors = 0;
    for (int i = 0; i < 512; i++) {
        data_x[i] = i + 0x12;
        data_z[i] = -1;
    }
    uint32_t* ax_value = (uint32_t*)data_x;
    asm("   mov      a12, %0":: "a"(ax_value));
    asm("   ee.ld.accx.ip    a12, 16");
    asm("   ee.ld.accx.ip    a12, 16");
    read_accx_reg(data_z);
    for (int i = 0 ; i < 5 ; i++) {
        if (data_x[16 + i] != data_z[i]) {
            printf("test_ld_accx_ip error[%i]: %2.2x != %2.2x \n", i, data_x[16 + i], data_z[i]);
            errors++;
        }
    }
    printf("test_ld_accx_ip has %i errors\n", errors);
}

void test_srs_accx()
{
    int errors = 0;
    for (int i = 0; i < 512; i++) {
        // data_x[i] = i + 0x10;
        data_x[i] = (i + 1) << 4;
        data_z[i] = -1;
    }
    uint32_t* ax_value = (uint32_t*)4;
    asm("   mov      a11, %0":: "a"(data_x));
    uint32_t* ay_value = (uint32_t*)4;
    asm("   mov      a12, %0":: "a"(ay_value));
    asm("   ee.ld.accx.ip  a11, 0");
    asm("   ee.srs.accx    a13, a12, 0");
    read_accx_reg(data_z);
    for (int i = 0 ; i < 5 ; i++) {
        if (data_x[i] >> 4 != data_z[i]) {
            printf("test_srs_accx error[%i]: %2.2x != %2.2x \n", i, data_x[16 + i], data_z[i]);
            errors++;
        }
    }
    printf("test_srs_accx has %i errors\n", errors);
    // printf("test_ld_accx_ip: %2.2x%2.2x%2.2x%2.2x%2.2x%2.2x%2.2x%2.2x\n", data_x[0],data_x[1],data_x[2],data_x[3],data_x[4],data_x[5],data_x[6],data_x[7]);
    // printf("test_ld_accx_ip: %2.2x%2.2x%2.2x%2.2x%2.2x%2.2x%2.2x%2.2x\n", data_z[0],data_z[1],data_z[2],data_z[3],data_z[4],data_z[5],data_z[6],data_z[7]);
}

void test_ld_qacc_x_x_xxx_ip()
{
    int errors = 0;
    for (int i = 0; i < 512; i++) {
        data_x[i] = i;
        data_z[i] = -1;
    }
    uint32_t* ax_value = (uint32_t*)data_x;
    asm("   mov      a12, %0":: "a"(ax_value));
    uint32_t* az_value = (uint32_t*)data_z;
    asm("   mov      a13, %0":: "a"(az_value));
    asm("   ee.ld.qacc_h.l.128.ip  a12, 16");
    asm("   ee.ld.qacc_l.l.128.ip  a12, 16");
    asm("   ee.ld.qacc_h.h.32.ip   a12, 4");
    asm("   ee.ld.qacc_l.h.32.ip   a12, 4");

    // asm("   ee.st.qacc_h.l.128.ip  a12, 16");
    // asm("   ee.st.qacc_l.l.128.ip  a12, 16");
    // asm("   ee.st.qacc_h.h.32.ip   a12, 4");
    // asm("   ee.st.qacc_l.h.32.ip   a12, 4");
    read_qacc_reg(data_z);
    printf("QACC_L = ");
    for (int i = 0 ; i < 10 ; i++) {
        printf("%2.2x", data_z[i]);
    }
    printf("\n");
    printf("QACC_H = ");
    for (int i = 0 ; i < 10 ; i++) {
        printf("%2.2x", data_z[10 + i]);
    }
    printf("\n");
}

void test_all()
{
    for (int i = 0; i < 1024; i++) {
        data_x[i] = i;
        data_y[i] = i;
    }

    write_accx_reg(data_x);
    read_accx_reg(data_y);
    printf("Read accx:\n");
    for (int i = 0; i < 5; i++) {
        if (data_x[i] != data_y[i]) {
            printf("error in line: %i, in file %s,  at value %2.2x expected %2.2x \n", __LINE__, __FILE__, data_x[i], data_y[i]);
        }
    }

    write_qacc_reg(data_x);
    read_qacc_reg(data_y);
    printf("Read qacc:\n");
    for (int i = 0; i < 40; i++) {
        if (data_x[i] != data_y[i]) {
            printf("error in line: %i, in file %s,  at value %2.2x expected %2.2x \n", __LINE__, __FILE__, data_x[i], data_y[i]);
        }
    }

    for (int i = 0; i < 1024; i++) {
        data_x[i] = i;
        data_y[i] = i;
    }
    test_translate_vld_64_s3();
    test_translate_ld_usar_128_s3(-1, -2, -3, -4, -5);
    for (int i = 0; i < 1024; i++) {
        data_x[i] = -(i + 1);
        data_y[i] = -(i + 1);
    }
    test_translate_ldqa_128_s3(-1, -2, -3, -4, -5);

    for (int i = 0; i < 1024; i++) {
        data_x[i] = i;
        data_y[i] = i;
    }
    test_translate_vldbc_s3(-1, -2, -3, -4, -5);
    test_translate_vst_64_s3(-1, -2, -3, -4, -5);
    test_translate_ldf_128_ip(-1, -2, -3, -4, -5);

    test_translate_zero(-1, -2, -3, -4, -5);
    translate_wrur(-1, -2, -3, -4, -5);
    test_translate_mov_qacc_s3(-1, -2, -3, -4, -5);
    // translate_movi_a_s3(-1,-2,-3,-4,-5);
    translate_movi_q_s3(-1, -2, -3, -4, -5);
    test_translate_zip_s3(-1, -2, -3, -4, -5);
    test_translate_vadds_s8_s3();
    test_translate_vadds_s16_s3();
    test_translate_vadds_s32_s3();
    test_translate_vadds_s8_ldincp_s3();
    test_translate_vadds_s8_stincp_s3();
    test_translate_vsubs_s8_s3();
    test_translate_vmul_s3();
    test_translate_cmul_s3();
    test_translate_vmulas_accx_s3();
    test_translate_vmulas_qacc_s3();
    test_translate_vsmulas_qacc_s3();
    test_translate_srcmb_qacc_s3();
    test_translate_vprelu_s3();
    test_translate_vrelu_s3();
    test_translate_vmax_s3();
    test_translate_vmin_s3();
    test_translate_vcmp_eq_s3();
    test_translate_vcmp_lt_s3();
    test_translate_vcmp_gt_s3();
    test_translate_bw_logic_s3();
    translate_src_q_s3();
    test_translate_sxci_2q_s3();
    test_translate_sxcxxp_2q_s3();
    test_translate_srcq_128_st_s3();
    test_translate_vsx32_s3();

    test_translate_r2bf_s3();
    test_translate_fft_cmul_ld_s3();
    test_translate_fft_ams_s16_ld_incp();
    test_translate_fft_ams_s16_ld_incp_uaup();
    test_translate_fft_ams_s16_ld_decp();

    test_translate_r2bf_st_s3();
    test_translate_fft_cmul_st_s3();
    test_translate_fft_ams_s16_st_incp(-1);
    test_translate_bitrev_s3();
    test_translate_fft_vst_decp_s3();
    test_translate_wr_mask_gpio_out_s3(-1);
    test_stq(123);
    test_ld_accx_ip();
    test_srs_accx();
    test_ld_qacc_x_x_xxx_ip();
}

void app_main(void)
{
    printf("++++++++++++++++++++++++++++++++++++++++\n");
    test_all();
    printf("++++++++++++++++++++++++++++++++++++++++\n");
    fflush(stdout);
}
