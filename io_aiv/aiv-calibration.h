#ifndef COLIBRI_DRIVERS_AIV_CALIBRATION_H
#define COLIBRI_DRIVERS_AIV_CALIBRATION_H

typedef union
{
    uint8_t data[128];
    struct
    {
        float k[4];     // index 0=AIN0, 1=AIN1...
        float m[4];
    };
} calibration_t;


#endif
