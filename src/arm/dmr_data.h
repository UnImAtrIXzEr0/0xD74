/* DMR packet data (ETSI TS 102 361-1 / -3): IPv4/UDP in an unconfirmed packet of rate 1/2 blocks, and the Motorola LRRP
   location report in it. Pure functions, host-tested by src/test/dmr_data_test.c. */
#ifndef DMR_DATA_H
#define DMR_DATA_H
#include <stdint.h>

#define DD_BLOCK      12                        /* bytes of a header or a rate 1/2 block */
#define DD_LRRP_PORT  4001u
#define DD_LRRP_LEN   19

/* data header + blocks for one UDP datagram to a radio ID (private) -> bursts (1 + blocks) of DD_BLOCK bytes, 0 = too long */
int dd_udp(uint32_t dst, uint32_t src, uint32_t port, uint32_t ip_id, const uint8_t *p, int n, uint8_t *out, int max_bursts);
/* its parts: the IPv4/UDP datagram (28 + n bytes); the CRC-32 behind an even number of bytes; the CRCs */
int dd_datagram(uint32_t dst, uint32_t src, uint32_t port, uint32_t ip_id, const uint8_t *p, int n, uint8_t *q);
void dd_put_crc(uint8_t *q, int body);
uint32_t dd_crc_packet(const uint8_t *p, int n);
uint32_t dd_crc_header(const uint8_t *p);
/* LRRP triggered location report without a request (ID 1), lat / lon in 1/10000 minutes -> DD_LRRP_LEN */
int dd_lrrp(int32_t lat, int32_t lon, uint8_t *o);
/* BrandMeister's position service for a DMR ID: <country code>999, 0 = no such ID */
uint32_t dd_aprs_id(uint32_t id);
#endif
