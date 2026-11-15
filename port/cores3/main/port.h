/* Shared by the CoreS3-SE port's files. Not part of the core. */
#ifndef PORT_H
#define PORT_H

/* Log free and minimum internal heap, the largest free internal block,
 * PSRAM use and the calling task's stack margin, tagged with `when`. */
void port_report_memory(const char *when);

#endif
