#include <stdlib.h>
#include <stdio.h>
#include <fcntl.h>
#include <stdbool.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>

// Helper function to write to the I2C bus directly, replacing system("i2cset ...")
static int axp2101_write_reg(unsigned char reg, unsigned char val)
{
    int fd;
    const char *device = "/dev/i2c-0";
    int addr = 0x34; // AXP2101 I2C address

    if ((fd = open(device, O_RDWR)) < 0)
    {
        perror("Failed to open /dev/i2c-0");
        return -1;
    }

    // I2C_SLAVE_FORCE is the equivalent of the '-f' flag in i2cset.
    // It forces access even if a kernel driver is currently bound to the AXP2101.
    if (ioctl(fd, I2C_SLAVE_FORCE, addr) < 0)
    {
        perror("Failed to acquire bus access");
        close(fd);
        return -1;
    }

    unsigned char buffer[2];
    buffer[0] = reg;
    buffer[1] = val;

    if (write(fd, buffer, 2) != 2)
    {
        perror("Failed to write to the i2c bus");
        close(fd);
        return -1;
    }

    close(fd);
    return 0;
}

/* GabagoolOS: one register read the way i2cget does it, -1 when it can't */
static int axp2101_read_reg(unsigned char reg)
{
    union i2c_smbus_data data;
    struct i2c_smbus_ioctl_data args = { I2C_SMBUS_READ, reg, I2C_SMBUS_BYTE_DATA, &data };
    int fd = open("/dev/i2c-0", O_RDWR), v = -1;
    if (fd < 0)
        return -1;
    if (ioctl(fd, I2C_SLAVE_FORCE, 0x34) >= 0 && ioctl(fd, I2C_SMBUS, &args) >= 0)
        v = data.byte;
    close(fd);
    return v;
}

/* GabagoolOS: the player's own charge current (bits 4:0 of 62H; 700 mA on
 * our R1), read before anything of ours wrote it and kept on the system
 * partition, so Off can put it back after a restart or a card swap */
#define AXP2101_ICC_STOCK "/usr/data/gabagool/charge-current-stock"
static int axp2101_icc_stock(void)
{
    static int stock = -1;
    if (stock >= 0)
        return stock;
    FILE *f = fopen(AXP2101_ICC_STOCK, "r");
    if (f)
    {
        if (fscanf(f, "%d", &stock) != 1 || stock < 1 || stock > 0x1f)
            stock = -1;
        fclose(f);
    }
    if (stock < 0)
    {
        int v = axp2101_read_reg(0x62);
        if (v < 0)
            return -1;
        stock = v & 0x1f ? v & 0x1f : 0x0d;    /* 0: only ever held by us */
        if ((f = fopen(AXP2101_ICC_STOCK, "w")))
        {
            fprintf(f, "%d\n", stock);
            fclose(f);
        }
    }
    return stock;
}

void set_charge_limit_voltage(int value)
{
    int reg_val;

    /*
     * AXP2101 REG 64H (CV charger voltage setting)
     * 0x01 = 4.00V
     * 0x02 = 4.10V
     * 0x03 = 4.20V
     * 0x04 = 4.35V
     * 0x05 = 4.40V (OF)
     */
    switch (value)
    {
    case 1:
        reg_val = 0x05; // 4.40V
        break;
    case 2:
        reg_val = 0x04; // 4.35V
        break;
    case 3:
        reg_val = 0x03; // 4.20V
        break;
    case 4:
        reg_val = 0x02; // 4.10V
        break;
    case 5:
        reg_val = 0x01; // 4.00V
        break;
    default:
        reg_val = 0;
        break;
    }
    if (reg_val == 0)
        return;

    axp2101_write_reg(0x64, reg_val);
}

static bool charging_held;                /* hold_charging() */
static int charge_current_asked;
void set_charge_current(int value)
{
    int reg_val = 0;
    charge_current_asked = value;
    
    /*
     * AXP2101 REG 62H (ICC charger setting)
     * N <= 8: 25 * N mA | N > 8: 200 + 100 * (N - 8) mA
     * 
     * MAPPED VALUES:
     * 0  (0x00) = 0mA        11 (0x0B) = 500mA
     * 1  (0x01) = 25mA       12 (0x0C) = 600mA
     * 2  (0x02) = 50mA       13 (0x0D) = 700mA (OF)
     * 3  (0x03) = 75mA       14 (0x0E) = 800mA
     * 4  (0x04) = 100mA      15 (0x0F) = 900mA
     * 5  (0x05) = 125mA      16 (0x10) = 1000mA
     * 6  (0x06) = 150mA      17 (0x11) = 1100mA
     * 7  (0x07) = 175mA      18 (0x12) = 1200mA
     * 8  (0x08) = 200mA      19 (0x13) = 1300mA
     * 9  (0x09) = 300mA      20 (0x14) = 1400mA
     * 10 (0x0A) = 400mA      21 (0x15) = 1500mA (Max)
     */
    int values[] = {0, 25, 50, 75, 100, 125, 150, 175, 200, 300, 400, 500, 600, 700, 800, 900, 1000, 1100, 1200, 1300, 1400, 1500};

    for (int i = 0; i < sizeof(values) / sizeof(values[0]); i++)
    {
        if (value == values[i])
        {
            reg_val = i;
            break;
        }
    }
    
    /* GabagoolOS: never above the player's own current, and 0 (off) puts
     * that back; only bits 4:0 change */
    int stock = axp2101_icc_stock();
    if (stock < 0)
        return;
    int want = charging_held ? 0 : reg_val && reg_val < stock ? reg_val : stock;
    int now = axp2101_read_reg(0x62);
    if (now < 0 || (now & 0x1f) == want)
        return;
    axp2101_write_reg(0x62, (unsigned char)((now & ~0x1f) | want));
}

/* GabagoolOS: no charging while a computer plays through the player, when
 * the switch says so: 0 mA, as the system's own "charger" file does. The
 * chip keeps the number with the player off, so power_off() lets go. */
void hold_charging(bool on)
{
    if (on == charging_held)
        return;
    charging_held = on;
    set_charge_current(charge_current_asked);
}

/* GabagoolOS: plugging a charger into a player that is off should start
 * it. The power chip does try, but the system's driver sets an 8 ms PWROK
 * delay (bits 1:0 of 25H) at every start and with that the processor never
 * comes up on our R1; 64 ms (both bits set) does. Read 0x18 on our R1. */
void set_poweron_delay(void)
{
    int v = axp2101_read_reg(0x25);
    if (v >= 0 && (v & 0x03) != 0x03)
        axp2101_write_reg(0x25, v | 0x03);
}
