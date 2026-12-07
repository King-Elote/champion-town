  /*
   * fpga_irqs_off.c - mask every FPGA-to-HPS interrupt at the ARM GIC.
   *
   * Why: on the 4.1 kernel of the DE10-Nano Xfce image, removing an overlay
   * leaves the interrupts of its altera,pio (gpio-altera) nodes ENABLED at the
   * GIC. While the FPGA is being reprogrammed, every FPGA interrupt line is held
   * high, so those stale interrupts fire forever and the board freezes.
   * Run this after "rmdir" of the old overlay and before adding the new one.
   * Drivers of the new overlay enable their own interrupts again.
   *
   * FPGA interrupts f2h_irq0[31:0] and f2h_irq1[31:0] are GIC SPI 40..103,
   * i.e. interrupt IDs 72..135. The GIC distributor is at 0xFFFED000; writing a
   * 1 to a bit of GICD_ICENABLERn (offset 0x180 + 4n) disables that interrupt.
   *
   * Build: gcc -O2 -Wall -o fpga_irqs_off fpga_irqs_off.c Run as root.
   */
  #include <fcntl.h>
  #include <stdint.h>
  #include <stdio.h>
  #include <sys/mman.h>
  #include <unistd.h>
#define GICD_BASE  0xFFFED000UL
#define ISENABLER  0x100
#define ICENABLER  0x180
#define FIRST_IRQ  72
#define LAST_IRQ   135
int main(void)
{
      int fd = open("/dev/mem", O_RDWR | O_SYNC);
      if (fd < 0) { perror("open /dev/mem"); return 1; }
      volatile uint32_t *gicd = mmap(0, 0x1000, PROT_READ | PROT_WRITE, MAP_SHARED, fd, GICD_BASE);
      if (gicd == MAP_FAILED) { perror("mmap"); return 1; }
      int masked = 0;
      for (int reg = FIRST_IRQ / 32; reg <= LAST_IRQ / 32; reg++) {
             uint32_t mask = 0;
             for (int bit = 0; bit < 32; bit++) {
                   int irq = reg * 32 + bit;
                   if (irq >= FIRST_IRQ && irq <= LAST_IRQ)
                          mask |= 1u << bit;
             }
             uint32_t on = gicd[(ISENABLER / 4) + reg] & mask;
             for (int bit = 0; bit < 32; bit++)
                   if (on & (1u << bit)) {
                          printf("masking FPGA interrupt: GIC %d (f2h_irq%d bit %d)\n",
                                      reg * 32 + bit, (reg * 32 + bit - FIRST_IRQ) / 32,
                                      (reg * 32 + bit - FIRST_IRQ) % 32);
                          masked++;
                   }
             if (on)
                   gicd[(ICENABLER / 4) + reg] = on;
      }
      printf("%d FPGA interrupt(s) masked.\n", masked);
      munmap((void *)gicd, 0x1000);
      close(fd);
      return 0;
}
