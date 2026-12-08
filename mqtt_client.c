/*==================================================================
  File Name: mqtt_client.c
  Author   : Emile
  ------------------------------------------------------------------
  Purpose  : MQTT client implementation for the STM8S207 brewery
             controller using W5500 Ethernet.
             Original file: PubSubClient.cpp v2.8 Nick O'Leary
  ------------------------------------------------------------------
  This file is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  This software is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this software.  If not, see <http://www.gnu.org/licenses/>.
  ================================================================== */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "mqtt_client.h"
#include "delay.h" /* needed for millis() */
#include "misc.h"  /* needed for temp87tos() and max4_u8() */
#include "command_interpreter.h" // needed for process_pwm_signal()
#include "max7219.h"
#include "pwm.h"

// External brewery control & status variables
extern uint8_t  hlt_elec1_pwm;        // duty-cycle (%) for HLT electric element 1
extern uint8_t  hlt_elec2_pwm;        // duty-cycle (%) for HLT electric element 2
extern uint8_t  hlt_elec3_pwm;        // duty-cycle (%) for HLT electric element 3
extern uint8_t  bk_elec1_pwm;         // duty-cycle (%) for Boil-kettle electric element 1
extern uint8_t  bk_elec2_pwm;         // duty-cycle (%) for Boil-kettle electric element 2
extern uint8_t  bk_elec3_pwm;         // duty-cycle (%) for Boil-kettle electric element 3
extern uint8_t  hlt_gas_pwm;          // duty-cycle (%) for gas-burner HLT
extern uint8_t  bk_gas_pwm;           // duty-cycle (%) for gas-burner Boil-kettle
extern bool     delayed_start_enable; // true = delayed start is enabled
extern uint8_t  delayed_start_std;    // state machine number, start in INIT state
extern uint16_t delayed_start_timer1; // actual counter (in 2-sec ticks -> /30 = min)
extern uint16_t delayed_start_time;   // total time (in 2-sec ticks -> /30 = min)
extern uint8_t  phases_present;       // bit 0: Phase 1 (always set), bit 1: Phase L2, bit 2: Phase L3

// External temperature & flow sensor variables
extern int16_t  thlt_temp_87;  // THLT Temperature in °C * 128
extern int16_t  tmlt_temp_87;  // TMLT Temperature in °C * 128
extern int16_t  thlt_ow_87;    // THLT Temperature in °C * 128
extern int16_t  thlt_ow2_87;   // THLT Temperature from 2nd DS18B20 in °C * 128
extern int16_t  tmlt_ow_87;    // TMLT Temperature in °C * 128
extern int16_t  tmlt_ow2_87;   // TMLT Temperature from 2nd DS18B20 in °C * 128
extern int16_t  tcfc_temp_87;  // TCFC Temperature in °C * 128
extern int16_t  tboil_temp_87; // TBOIL Temperature in °C * 128
extern uint16_t lm35_temp;     // LM35 Temperature in E-2 °C
extern uint32_t flow_hlt_mlt;  // Flow 1: HLT to MLT flow count
extern uint32_t flow_mlt_boil; // Flow 2: MLT to Boil-kettle flow count
extern uint32_t flow_cfc_out;  // Flow 3 Count from flow-sensor at output of CFC
extern uint32_t flow4;         // Flow 4 Count from HLT-CFC to MLT-top return
extern uint8_t  max7219dig2;   // Frontpanel LEDs MAX7219 DIG2

// Internal mqtt variables
SOCKET          mqtt_sock;
uint16_t        mqtt_local_port = 1024;
uint8_t         buffer[MQTT_MAX_PACKET_SIZE];
uint16_t        nextMsgId;
uint32_t        lastOutActivity;
uint32_t        lastInActivity;
bool            pingOutstanding;
mqtt_callback_t user_callback;
uint8_t         server_ip[4];
uint16_t        server_port;
int8_t          _state = MQTT_DISCONNECTED;

/*------------------------------------------------------------------
  Purpose  : This function periodically sends one brewery sensor or
             status entity per call to the MQTT broker (round-robin).
  Variables: -
  Returns  : -
  ------------------------------------------------------------------*/
void mqtt_publish_task(void)
{
    static uint8_t step = 0;
    char val_str[32];
    uint8_t hp; // HLT percentage
    uint8_t bp; // BK  percentage
    uint8_t vv; // Valves number
    
    if (!mqtt_connected()) return;

    switch (step)
    {
        case 0:  sprintf(val_str, "%u.%02u", lm35_temp / 100, lm35_temp % 100);
                 mqtt_publish("brewery/temps/lm35",     val_str, false); break;
        case 1:  temp87tos(val_str, thlt_temp_87);
                 mqtt_publish("brewery/temps/thlt_i2c", val_str, false); break;
        case 2:  temp87tos(val_str, thlt_ow_87);
                 mqtt_publish("brewery/temps/thlt_ow1", val_str, false); break;
        case 3:  temp87tos(val_str, thlt_ow2_87);
                 mqtt_publish("brewery/temps/thlt_ow2", val_str, false); break;
        case 4:  temp87tos(val_str, tmlt_temp_87);
                 mqtt_publish("brewery/temps/tmlt_i2c", val_str, false); break;
        case 5:  temp87tos(val_str, tmlt_ow_87);
                 mqtt_publish("brewery/temps/tmlt_ow1", val_str, false); break;
        case 6:  temp87tos(val_str, tmlt_ow2_87);
                 mqtt_publish("brewery/temps/tmlt_ow2", val_str, false); break;
        case 7:  temp87tos(val_str, tcfc_temp_87);
                 mqtt_publish("brewery/temps/tcfc",     val_str, false); break;
        case 8:  temp87tos(val_str, tboil_temp_87);
                 mqtt_publish("brewery/temps/tbk",      val_str, false); break;
        case 9:  sprintf(val_str, "%lu", flow_hlt_mlt);
                 mqtt_publish("brewery/flows/f1",       val_str, false); break;
        case 10: sprintf(val_str, "%lu", flow_mlt_boil);
                 mqtt_publish("brewery/flows/f2",       val_str, false); break;
        case 11: sprintf(val_str, "%lu", flow_cfc_out);
                 mqtt_publish("brewery/flows/f3",       val_str, false); break;
        case 12: sprintf(val_str, "%lu", flow4);
                 mqtt_publish("brewery/flows/f4",       val_str, false); break;
        case 13: 
            hp = max4_u8(hlt_elec1_pwm, hlt_elec2_pwm, hlt_elec3_pwm, hlt_gas_pwm);
            sprintf(val_str, "%u", hp);
            mqtt_publish("brewery/hlt/pwr/state", val_str, true);
            break;
        case 14: 
            bp = max4_u8(bk_elec1_pwm, bk_elec2_pwm, bk_elec3_pwm, bk_gas_pwm);
            sprintf(val_str, "%u", bp);
            mqtt_publish("brewery/bk/pwr/state", val_str, true);
            break;
        case 15:
            if (delayed_start_std == 1)      strcpy(val_str,"Delay");
            else if (delayed_start_std == 2) strcpy(val_str,"Started");
            else                             strcpy(val_str,"Off");
            mqtt_publish("brewery/delay/status", val_str, false);
            break;
        case 16:    
            mqtt_publish("brewery/delay/enable/state", delayed_start_enable ? "ON" : "OFF", true);
            break;
        case 17:
            sprintf(val_str, "%u", delayed_start_timer1 / 30);
            mqtt_publish("brewery/delay/timer", val_str, false);
            break;
        case 18:
            sprintf(val_str, "%u", delayed_start_time / 30);
            mqtt_publish("brewery/delay/time/state", val_str, true);
            break;
        case 19:
            sprintf(val_str, "L1%s%s", 
                    (phases_present & 0x02) ? " + L2" : "",
                    (phases_present & 0x04) ? " + L3" : "");
            mqtt_publish("brewery/info/phases", val_str, false);
            break;
        case 20: mqtt_publish("brewery/hlt/g/state",    HLT_230Vb         ? "ON" : "OFF", true); break;
        case 21: mqtt_publish("brewery/hlt/e1/state",   hlt_elec1_pwm > 0 ? "ON" : "OFF", true); break;
        case 22: mqtt_publish("brewery/hlt/e2/state",   hlt_elec2_pwm > 0 ? "ON" : "OFF", true); break;
        case 23: mqtt_publish("brewery/hlt/e3/state",   hlt_elec3_pwm > 0 ? "ON" : "OFF", true); break;
        case 24: mqtt_publish("brewery/bk/g/state",     BOIL_230Vb        ? "ON" : "OFF", true); break;
        case 25: mqtt_publish("brewery/bk/e1/state",    bk_elec1_pwm > 0  ? "ON" : "OFF", true); break;
        case 26: mqtt_publish("brewery/bk/e2/state",    bk_elec2_pwm > 0  ? "ON" : "OFF", true); break;
        case 27: mqtt_publish("brewery/bk/e3/state",    bk_elec3_pwm > 0  ? "ON" : "OFF", true); break;
        case 28: mqtt_publish("brewery/pumps/p1/state", PUMP_230Vb        ? "ON" : "OFF", true); break;
        case 29: mqtt_publish("brewery/pumps/p2/state", PUMP2_230Vb       ? "ON" : "OFF", true); break;
        case 30: case 31: case 32: case 33: case 34: case 35: case 36: case 37:
            vv = (uint8_t)(step - 29); // v = 1..8
            sprintf(val_str, "brewery/valves/v%u/state", vv);
            mqtt_publish(val_str, (PB_ODR & (1U << (vv - 1))) ? "ON" : "OFF", true);
            break;
    } // switch
    if (++step > 37) step = 0;
} // mqtt_publish_task()

/*------------------------------------------------------------------
  Purpose  : Callback function called when an MQTT message arrives
             from Home Assistant. Parses topics and controls pumps,
             valves, heaters, and delayed start.
  Variables: topic   : null-terminated topic string
             payload : byte array with message (NOT null-terminated!)
             length  : length of payload in bytes
  Returns  : -
  ------------------------------------------------------------------*/
void mqtt_callback(char *topic, uint8_t *payload, uint16_t length)
{
    char    cmd_buf[24];
    bool    turn_on;
    uint8_t pwr;
    
    if (length >= sizeof(cmd_buf)) length = sizeof(cmd_buf) - 1;
    memcpy(cmd_buf, payload, length);
    cmd_buf[length] = '\0';
    turn_on = !strcmp(cmd_buf, "ON");
    
    // 1. Pumps ("brewery/pumps/p1/set" .. "p2/set")
    if (!strncmp(topic, "brewery/pumps/p", 15) && !strcmp(&topic[16], "/set"))
    {
        uint8_t p_nr = (uint8_t)(topic[15] - '0');
        if (p_nr == 1)
        {
            PUMP_230Vb = turn_on ? 1 : 0;
            if (turn_on) max7219dig2 |= MAX7219D2P1; else max7219dig2 &= ~MAX7219D2P1;
            mqtt_publish("brewery/pumps/p1/state", turn_on ? "ON" : "OFF", true);
        } // if
        else if (p_nr == 2)
        {
            PUMP2_230Vb = turn_on ? 1 : 0;
            if (turn_on) max7219dig2 |= MAX7219D2P2; else max7219dig2 &= ~MAX7219D2P2;
            mqtt_publish("brewery/pumps/p2/state", turn_on ? "ON" : "OFF", true);
        } // if
    } // if
    // 2. Solenoid valves ("brewery/valves/v1/set" .. "v8/set")
    else if (!strncmp(topic, "brewery/valves/v", 16) && !strcmp(&topic[17], "/set"))
    {
        uint8_t v_nr = (uint8_t)(topic[16] - '0');
        if (v_nr >= 1 && v_nr <= 8)
        {
            uint8_t mask = (uint8_t)(1U << (v_nr - 1));
            char st_topic[28];
            if (turn_on) PB_ODR |= mask; else PB_ODR &= ~mask;
            max7219_write(MAX7219_DIG1 | PB_ODR);
            sprintf(st_topic, "brewery/valves/v%d/state", v_nr);
            mqtt_publish(st_topic, turn_on ? "ON" : "OFF", true);
        } // if
    } // if
    // 3. HLT Heating ("brewery/hlt/pwr/set", "g/set", "e1/set", "e2/set", "e3/set")
    else if (!strncmp(topic, "brewery/hlt/", 12))
    {
        uint8_t h_mask = (HLT_230Vb ? 1 : 0) | (hlt_elec1_pwm > 0 ? 4 : 0) |
                         (hlt_elec2_pwm > 0 ? 8 : 0) | (hlt_elec3_pwm > 0 ? 16 : 0);
        
        if (!strcmp(&topic[12], "pwr/set"))
        {
            if (cmd_buf[0] >= '0' && cmd_buf[0] <= '9')
            {
                char st_str[6];
                pwr = (uint8_t)atoi(cmd_buf);
                if (pwr > 100) pwr = 100;

                // Apply new power percentage directly to active HLT elements
                process_pwm_signal(PWM_HLT, pwr, h_mask);

                // Confirm updated power value back to Home Assistant
                sprintf(st_str, "%u", pwr);
                mqtt_publish("brewery/hlt/pwr/state", st_str, true);
            } // if
        } // if
        else
        { // "g/set", "e1/set", "e2/set", "e3/set"
          uint8_t bit = 0;
          const char *st_topic = NULL;

          if      (!strcmp(&topic[12], "g/set"))  { bit = 1;  st_topic = "brewery/hlt/g/state";  }
          else if (!strcmp(&topic[12], "e1/set")) { bit = 4;  st_topic = "brewery/hlt/e1/state"; }
          else if (!strcmp(&topic[12], "e2/set")) { bit = 8;  st_topic = "brewery/hlt/e2/state"; }
          else if (!strcmp(&topic[12], "e3/set")) { bit = 16; st_topic = "brewery/hlt/e3/state"; }

          if (bit > 0)
          {
              if (turn_on) h_mask |= bit; else h_mask &= ~bit;
              // Use current max percentage (or 100% if all elements were at 0)
              pwr = max4_u8(hlt_elec1_pwm, hlt_elec2_pwm, hlt_elec3_pwm, hlt_gas_pwm);
              if (pwr == 0) pwr = 100;
              process_pwm_signal(PWM_HLT, (turn_on || h_mask) ? pwr : 0, h_mask);
              mqtt_publish(st_topic, turn_on ? "ON" : "OFF", true);
          } // if
        } // else
    } // else if
    // 4. Boil Kettle Heating ("brewery/bk/pwr/set", "g/set", "e1/set", "e2/set", "e3/set")
    else if (!strncmp(topic, "brewery/bk/", 11))
    {
        uint8_t b_mask = (BOIL_230Vb ? 1 : 0) | (bk_elec1_pwm > 0 ? 4 : 0) |
                         (bk_elec2_pwm > 0 ? 8 : 0) | (bk_elec3_pwm > 0 ? 16 : 0);

        if (!strcmp(&topic[11], "pwr/set"))
        {
            if (cmd_buf[0] >= '0' && cmd_buf[0] <= '9')
            {
                char st_str[6];
                pwr = (uint8_t)atoi(cmd_buf);
                if (pwr > 100) pwr = 100;

                // Apply new power percentage directly to active BK elements
                process_pwm_signal(PWM_BK, pwr, b_mask);

                // Confirm updated power value back to Home Assistant
                sprintf(st_str, "%u", pwr);
                mqtt_publish("brewery/bk/pwr/state", st_str, true);
            } // if
        } // if
        else
        {
          uint8_t bit = 0;
          const char *st_topic = NULL;

          if      (!strcmp(&topic[11], "g/set"))  { bit = 1;  st_topic = "brewery/bk/g/state";  }
          else if (!strcmp(&topic[11], "e1/set")) { bit = 4;  st_topic = "brewery/bk/e1/state"; }
          else if (!strcmp(&topic[11], "e2/set")) { bit = 8;  st_topic = "brewery/bk/e2/state"; }
          else if (!strcmp(&topic[11], "e3/set")) { bit = 16; st_topic = "brewery/bk/e3/state"; }

          if (bit > 0)
          {
              if (turn_on) b_mask |= bit; else b_mask &= ~bit;
              // Use current max percentage (or 100% if all elements were at 0)
                pwr = max4_u8(bk_elec1_pwm, bk_elec2_pwm, bk_elec3_pwm, bk_gas_pwm);
                if (pwr == 0) pwr = 100;
                process_pwm_signal(PWM_BK, (turn_on || b_mask) ? pwr : 0, b_mask);
              mqtt_publish(st_topic, turn_on ? "ON" : "OFF", true);
          } // if
        } // else
    } // else if
    // 5. Delayed Start ("brewery/delay/time/set" en "brewery/delay/enable/set")
    else if (!strncmp(topic, "brewery/delay/", 14))
    {
        if (!strcmp(&topic[14], "time/set"))
        {
            if (cmd_buf[0] >= '0' && cmd_buf[0] <= '9')
            {
                char st_str[8];
                uint16_t mins = (uint16_t)atoi(cmd_buf);
                if (mins < 1) mins = 1;
                if (mins > 1440) mins = 1440;

                delayed_start_time = mins * 30;
                sprintf(st_str, "%u", mins);
                mqtt_publish("brewery/delay/time/state", st_str, true);
            } // if
        } // if
        else if (!strcmp(&topic[14], "enable/set"))
        {
            if (turn_on && delayed_start_time > 0)
            {
                delayed_start_enable = 1;
                mqtt_publish("brewery/delay/enable/state", "ON", true);
            } // if
            else
            {
                delayed_start_enable = 0;
                mqtt_publish("brewery/delay/enable/state", "OFF", true);
            } // else
        } // else if
    } // else if
} // mqtt_callback()

/*-----------------------------------------------------------------------------
  Purpose  : Establishes a TCP connection to the MQTT broker via W5500.
  Variables: ip   : the IP-address of the MQTT broker (4 bytes)
             port : the TCP port to connect to
  Returns  : false: error/timeout, true: connection established
  ---------------------------------------------------------------------------*/
bool eth_mqtt_connect(uint8_t* ip, uint16_t port)
{
    if (socketStatus(mqtt_sock) != SnSR_CLOSED) 
    {
        close(mqtt_sock);
    } // if

    mqtt_local_port++;
    if (mqtt_local_port < 1024)
    {
        mqtt_local_port = 1024;
    } // if

    if (socket(mqtt_sock, SnMR_TCP, mqtt_local_port, 0x00) == 0) 
    {
        return false;
    } // if

    if (connect(mqtt_sock, ip, port) == 0) 
    {
        close(mqtt_sock);
        return false;
    } // if

    uint32_t start = millis();
    while (socketStatus(mqtt_sock) != SnSR_ESTABLISHED) 
    {
        if (millis() - start >= ((uint32_t)MQTT_SOCKET_TIMEOUT * 1000UL)) 
        {
            close(mqtt_sock);
            return false;
        } // if
    } // while
    return true;
} // eth_mqtt_connect()

/*-----------------------------------------------------------------------------
  Purpose  : Checks if the underlying TCP socket connection is active.
  Variables: -
  Returns  : false: not connected, true: connected!
  ---------------------------------------------------------------------------*/
bool eth_mqtt_connected(void)
{
    uint8_t s = socketStatus(mqtt_sock);
    return (s == SnSR_ESTABLISHED || (s == SnSR_CLOSE_WAIT && recvAvailable(mqtt_sock) > 0));
} // eth_mqtt_connected()

/*-----------------------------------------------------------------------------
  Purpose  : Gracefully disconnects and closes the W5500 TCP socket.
  Variables: -
  Returns  : -
  ---------------------------------------------------------------------------*/
void eth_mqtt_stop(void) 
{
    disconnect(mqtt_sock);
    uint32_t start = millis();
    while (socketStatus(mqtt_sock) != SnSR_CLOSED && (millis() - start < 500UL)) 
    {
        // Wait shortly for TCP disconnect
    } // while
    close(mqtt_sock);
} // eth_mqtt_stop()

/*-----------------------------------------------------------------------------
  Purpose  : Writes raw data bytes to the MQTT broker over TCP.
  Variables: buf : pointer to the buffer containing the data to write
             len : number of bytes to write
  Returns  : Number of bytes actually sent
  ---------------------------------------------------------------------------*/
uint16_t eth_mqtt_write(const uint8_t* buf, uint16_t len) 
{
    return send(mqtt_sock, buf, len);
} // eth_mqtt_write()

/*-----------------------------------------------------------------------------
  Purpose  : Checks how many unread bytes are available from the MQTT broker.
  Variables: -
  Returns  : Number of available bytes (0 if none)
  ---------------------------------------------------------------------------*/
uint16_t eth_mqtt_available(void) 
{
    int16_t avail = recvAvailable(mqtt_sock);
    return (avail > 0) ? (uint16_t)avail : 0;
} // eth_mqtt_available()

/*-----------------------------------------------------------------------------
  Purpose  : Reads 1 byte from the MQTT broker socket.
  Variables: -
  Returns  : The byte read (0..255), or -1 if no byte could be read
  ---------------------------------------------------------------------------*/
int16_t eth_mqtt_read(void) 
{
    uint8_t b;
    if (recv(mqtt_sock, &b, 1) == 1) 
    {
        return (int16_t)b;
    } // if
    return -1;
} // eth_mqtt_read()

/*-----------------------------------------------------------------------------
  Purpose  : Writes a UTF-8 string into the packet buffer prefixed with its
             2-byte length (MSB, LSB) according to MQTT specification.
  Variables: string : null-terminated string to write
             buf    : target packet buffer
             pos    : starting index in buf
  Returns  : Updated buffer index after writing length + string
  ---------------------------------------------------------------------------*/
uint16_t write_string(const char* string, uint8_t* buf, uint16_t pos) 
{
    const char* idp = string;
    uint16_t      i = 0;

    pos += 2;
    while (*idp) 
    {
        buf[pos++] = *idp++;
        i++;
    } // while
    buf[pos-i-2] = (uint8_t)(i >> 8);
    buf[pos-i-1] = (uint8_t)(i & 0xFF);
    return pos;
} // write_string()

/*-----------------------------------------------------------------------------
  Purpose  : Builds an MQTT fixed header (control packet type + variable
             remaining length encoding) right before the payload in buf.
  Variables: header : MQTT control packet type and flags
             buf    : packet buffer (payload starts at MQTT_MAX_HEADER_SIZE)
             length : length of the variable header + payload in bytes
  Returns  : Total length of the generated header in bytes (2..5)
  ---------------------------------------------------------------------------*/
uint8_t build_header(uint8_t header, uint8_t* buf, uint16_t length) 
{
    uint8_t  lenBuf[5];
    uint8_t  llen = 0;
    uint8_t  digit;
    uint8_t  pos = 0;
    uint16_t len = length;

    do 
    {
        digit = len & 127;
        len >>= 7;
        if (len > 0) 
        {
            digit |= 0x80;
        } // if
        lenBuf[pos++] = digit;
        llen++;
    } 
    while (len > 0);

    buf[MQTT_MAX_HEADER_SIZE-1-llen] = header;
    for (uint8_t i = 0; i < llen; i++) 
    {
        buf[MQTT_MAX_HEADER_SIZE - llen + i] = lenBuf[i];
    } // for i
    return llen + 1;
} // build_header()

/*-----------------------------------------------------------------------------
  Purpose  : Prepends the MQTT header to the payload in buf and transmits the
             complete MQTT packet over TCP.
  Variables: header : MQTT control packet type and flags
             buf    : packet buffer
             length : length of variable header + payload in bytes
  Returns  : true if the entire packet was sent successfully, false otherwise
  ---------------------------------------------------------------------------*/
bool write_packet(uint8_t header, uint8_t* buf, uint16_t length) 
{
    uint16_t rc;
    uint8_t hlen = build_header(header, buf, length);

    rc = eth_mqtt_write(buf + (MQTT_MAX_HEADER_SIZE - hlen), length + hlen);
    lastOutActivity = millis();
    return (rc == (hlen + length));
} // write_packet()

/*-----------------------------------------------------------------------------
  Purpose  : Blocking read of a single byte from the MQTT broker with timeout
  Variables: result: pointer where the read byte will be stored
  Returns  : true if a byte was read before timeout, false otherwise
  ---------------------------------------------------------------------------*/
bool read_byte(uint8_t* result)
{
    uint32_t previousMillis = millis();
    while (!eth_mqtt_available()) 
    {
        uint32_t currentMillis = millis();
        if (currentMillis - previousMillis >= ((uint32_t)MQTT_SOCKET_TIMEOUT * 1000UL)) 
        {
            return false;
        } // if
    } // while
    int16_t val = eth_mqtt_read();
    if (val < 0) return false;
    *result = (uint8_t)val;
    return true;
} // read_byte()

/*-----------------------------------------------------------------------------
  Purpose  : Reads an incoming MQTT packet from the socket into global buffer[]
  Variables: lengthLength: pointer to store the byte-count of the encoded
                           Remaining Length field (1..4 bytes)
  Returns  : Total packet length in bytes, or 0 on error/oversized packet
  ---------------------------------------------------------------------------*/
uint32_t read_packet(uint8_t* lengthLength)
{
    uint16_t len = 0;
    if (!read_byte(&buffer[len++])) return 0;

    uint32_t multiplier = 1;
    uint32_t length = 0;
    uint8_t  digit = 0;

    do 
    {
        if (len == 5) 
        {   // Invalid remaining length encoding - kill the connection
            _state = MQTT_DISCONNECTED;
            eth_mqtt_stop();
            return 0;
        } // if
        if (!read_byte(&digit)) return 0;
        buffer[len++] = digit;
        length += (digit & 127) * multiplier;
        multiplier <<= 7; //multiplier *= 128
    } 
    while ((digit & 128) != 0);

    *lengthLength = len - 1;

    for (uint32_t i = 0; i < length; i++) 
    {
        if (!read_byte(&digit)) return 0;
        if (len < MQTT_MAX_PACKET_SIZE) 
        {
            buffer[len] = digit;
        } // if
        len++;
    } // for i

    if (len > MQTT_MAX_PACKET_SIZE) 
    {
        len = 0; // Packet too large for buffer, ignored
    } // if
    return len;
} // read_packet()

/*-----------------------------------------------------------------------------
  Purpose  : Initializes the MQTT client parameters
  Variables: sock: W5500 hardware socket number to use (0..7)
             broker_ip: pointer to 4-byte IP address of the MQTT broker
             port: TCP port of the MQTT broker (usually 1883)
             callback: function pointer for handling incoming PUBLISH messages
  Returns  : -
  ---------------------------------------------------------------------------*/
void mqtt_init(SOCKET sock, const uint8_t* broker_ip, uint16_t port, mqtt_callback_t callback) 
{
    mqtt_sock = sock;
    memcpy(server_ip, broker_ip, 4);
    server_port = port;
    user_callback = callback;
    _state = MQTT_DISCONNECTED;
} // mqtt_init()

/*-----------------------------------------------------------------------------
  Purpose  : Establishes a TCP + MQTT 3.1.1 session with the MQTT broker
  Variables: client_id: unique client identifier string
             user: MQTT username (NULL if not used)
             pass: MQTT password (NULL if not used)
             will_topic: Last Will & Testament topic (NULL if not used)
             will_qos: Last Will QoS level (0, 1, or 2)
             will_retain: true if Last Will message should be retained
             will_messages: Last Will payload string
  Returns  : false: connection failed, true: connected to MQTT broker
  ---------------------------------------------------------------------------*/
bool mqtt_connect(const char* client_id, const char* user, const char* pass,
                  const char* will_topic, uint8_t will_qos, bool will_retain, const char* will_message) 
{
    if (!mqtt_connected()) 
    {
        if (client_id == NULL)
        {
            _state = MQTT_CONNECT_BAD_CLIENT_ID;
            return false;
        } // if

        // Calculate total required packet length before writing to buffer[]
        // Fixed header (max 5) + Variable header (10) + 2-byte length prefix per string
        uint16_t total_len = MQTT_MAX_HEADER_SIZE + 10 + 2 + (uint16_t)strlen(client_id);
        const char* w_msg = (will_message != NULL) ? will_message : "";

        if (will_topic != NULL)
        {
            total_len += 2 + (uint16_t)strlen(will_topic) + 2 + (uint16_t)strlen(w_msg);
        } // if
        if (user != NULL)
        {
            total_len += 2 + (uint16_t)strlen(user);
            if (pass != NULL)
            {
                total_len += 2 + (uint16_t)strlen(pass);
            } // if
        } // if

        if (total_len > MQTT_MAX_PACKET_SIZE)
        {
            _state = MQTT_CONNECT_FAILED;
            return false; // CONNECT packet doesn't fit in buffer!
        } // if

        if (eth_mqtt_connect(server_ip, server_port)) 
        {
            nextMsgId = 1;
            uint16_t length = MQTT_MAX_HEADER_SIZE;

            // MQTT 3.1.1 header
            uint8_t d[7] = {0x00, 0x04, 'M', 'Q', 'T', 'T', MQTT_VERSION};
            for (uint8_t j = 0; j < 7; j++) 
            {
                buffer[length++] = d[j];
            } // for j

            uint8_t v = 0x02; // Clean session
            if (will_topic != NULL) 
            {
                v |= 0x04 | (will_qos << 3);
                if (will_retain) 
                {
                    v |= 0x20;
                } // if
            } // if
            if (user != NULL) 
            {
                v |= 0x80;
                if (pass != NULL) 
                {
                    v |= 0x40;
                } // if
            } // if
            buffer[length++] = v;

            buffer[length++] = (uint8_t)(MQTT_KEEPALIVE >> 8);
            buffer[length++] = (uint8_t)(MQTT_KEEPALIVE & 0xFF);

            length = write_string(client_id, buffer, length);
            if (will_topic != NULL) 
            {
                length = write_string(will_topic, buffer, length);
                length = write_string(w_msg, buffer, length);
            } // if
            if (user != NULL) 
            {
                length = write_string(user, buffer, length);
                if (pass != NULL) 
                {
                    length = write_string(pass, buffer, length);
                } // if
            } // if

            write_packet(MQTTCONNECT, buffer, length - MQTT_MAX_HEADER_SIZE);

            lastInActivity = millis();
            lastOutActivity = millis();

            while (!eth_mqtt_available()) 
            {
                if (millis() - lastInActivity >= ((uint32_t)MQTT_SOCKET_TIMEOUT * 1000UL)) 
                {
                    _state = MQTT_CONNECTION_TIMEOUT;
                    eth_mqtt_stop();
                    return false;
                } // if
            } // while

            uint8_t llen;
            uint32_t len = read_packet(&llen);

            if (len == 4) 
            {
                if (buffer[3] == 0) 
                {
                    lastInActivity = millis();
                    pingOutstanding = false;
                    _state = MQTT_CONNECTED;
                    return true;
                } // if
                else
                {
                    _state = buffer[3];
                } // else
            } // if
            eth_mqtt_stop();
        } // if (eth_mqtt_connect())
        else
        {
            _state = MQTT_CONNECT_FAILED;
        } // else
        return false;
    } // if (!mqtt_connected())
    return true;
} // mqtt_connect()

/*-----------------------------------------------------------------------------
  Purpose  : Sends an MQTT DISCONNECT packet and closes the TCP connection
  Variables: -
  Returns  : -
  ---------------------------------------------------------------------------*/
void mqtt_disconnect(void) 
{
    buffer[0] = MQTTDISCONNECT;
    buffer[1] = 0;
    eth_mqtt_write(buffer, 2);
    _state = MQTT_DISCONNECTED;
    eth_mqtt_stop();
    lastInActivity = millis();
    lastOutActivity = millis();
} // mqtt_disconnect()

/*-----------------------------------------------------------------------------
  Purpose  : Publishes a null-terminated string payload to an MQTT topic
  Variables: topic: the topic string, such as 'flows/f4'
             payload: null-terminated payload string, e.g. "ON"
             retained: true = broker retains last message, false = volatile
  Returns  : false: publish error, true: success
  ---------------------------------------------------------------------------*/
bool mqtt_publish(const char* topic, const char* payload, bool retained) 
{
    return mqtt_publish_bytes(topic, (const uint8_t*)payload, strlen(payload), retained);
} // mqtt_publish()

/*-----------------------------------------------------------------------------
  Purpose  : Publishes a raw byte array payload to an MQTT topic (QoS 0)
  Variables: topic:  null-terminated topic string
             payload: pointer to the byte buffer containing the data
             plength: number of payload bytes to publish
             retained: true = broker retains last message, false = volatile
  Returns  : false: publish error or buffer overflow, true: success
  ---------------------------------------------------------------------------*/
bool mqtt_publish_bytes(const char* topic, const uint8_t* payload, uint16_t plength, bool retained) 
{
    if (mqtt_connected()) 
    {
        if (MQTT_MAX_PACKET_SIZE < MQTT_MAX_HEADER_SIZE + 2 + strlen(topic) + plength) 
        {
            return false; // Packet doesn't fit in buffer!
        } // if
        uint16_t length = MQTT_MAX_HEADER_SIZE;
        length = write_string(topic, buffer, length);

        for (uint16_t i = 0; i < plength; i++) 
        {
            buffer[length++] = payload[i];
        } // for i

        uint8_t header = MQTTPUBLISH;
        if (retained) 
        {
            header |= 1;
        } // if
        return write_packet(header, buffer, length - MQTT_MAX_HEADER_SIZE);
    } // if
    return false;
} // mqtt_publish_bytes()

/*-----------------------------------------------------------------------------
  Purpose  : Subscribes to an MQTT topic (with QoS 0)
  Variables: topic: null-terminated topic filter string (wildcards +/# allowed)
  Returns  : false: not connected or topic too long, true: SUBSCRIBE sent
  ---------------------------------------------------------------------------*/
bool mqtt_subscribe(const char* topic) 
{
    if (MQTT_MAX_PACKET_SIZE < 9 + strlen(topic)) 
    {
        return false;
    } // if
    if (mqtt_connected()) 
    {
        uint16_t length = MQTT_MAX_HEADER_SIZE;
        nextMsgId++;
        if (nextMsgId == 0) nextMsgId = 1;

        buffer[length++] = (uint8_t)(nextMsgId >> 8);
        buffer[length++] = (uint8_t)(nextMsgId & 0xFF);
        length = write_string(topic, buffer, length);
        buffer[length++] = 0; // QoS 0

        return write_packet(MQTTSUBSCRIBE | MQTTQOS1, buffer, length - MQTT_MAX_HEADER_SIZE);
    } // if
    return false;
} // mqtt_subscribe()

/*-----------------------------------------------------------------------------
  Purpose  : Unsubscribes from an MQTT topic
  Variables: topic: null-terminated topic filter string
  Returns  : false: not connected or topic too long, true: UNSUBSCRIBE sent
  ---------------------------------------------------------------------------*/
bool mqtt_unsubscribe(const char* topic) 
{
    if (MQTT_MAX_PACKET_SIZE < 9 + strlen(topic)) 
    {
        return false;
    } // if
    if (mqtt_connected()) 
    {
        uint16_t length = MQTT_MAX_HEADER_SIZE;
        nextMsgId++;
        if (nextMsgId == 0) nextMsgId = 1;

        buffer[length++] = (uint8_t)(nextMsgId >> 8);
        buffer[length++] = (uint8_t)(nextMsgId & 0xFF);
        length = write_string(topic, buffer, length);

        return write_packet(MQTTUNSUBSCRIBE | MQTTQOS1, buffer, length - MQTT_MAX_HEADER_SIZE);
    } // if
    return false;
} // mqtt_unsubscribe()

/*-----------------------------------------------------------------------------
  Purpose  : Main MQTT housekeeping loop; handles Keep-Alive pings and
             dispatches incoming PUBLISH packets to user_callback
  Variables: -
  Returns  : false: connection lost/timeout, true: still connected
  ---------------------------------------------------------------------------*/
bool mqtt_loop(void) 
{
    if (mqtt_connected()) 
    {
        uint32_t t = millis();
        uint8_t  tx_buf[4]; // Dedicated small TX buffer for PINGREQ / PUBACK
        
        // Check if it is time for a Keep-Alive ping
        if ((t - lastInActivity  > (uint32_t)MQTT_KEEPALIVE * 1000UL) ||
            (t - lastOutActivity > (uint32_t)MQTT_KEEPALIVE * 1000UL)) 
        {
            if (pingOutstanding) 
            {
                _state = MQTT_CONNECTION_TIMEOUT;
                eth_mqtt_stop();
                return false;
            } // if
            else
            {
                tx_buf[0] = MQTTPINGREQ;
                tx_buf[1] = 0;
                eth_mqtt_write(tx_buf, 2);
                lastOutActivity = t;
                lastInActivity  = t;
                pingOutstanding = true;
            } // else
        } // if

        // Check if data is present at W5500 socket
        if (eth_mqtt_available()) 
        {
            uint8_t llen;
            uint16_t len = (uint16_t)read_packet(&llen);
            uint16_t msgId = 0;
            uint8_t* payload;

            if (len > 0) 
            {
                lastInActivity = t;
                uint8_t type = buffer[0] & 0xF0;

                if (type == MQTTPUBLISH) 
                {
                    if ((user_callback != NULL) && (len >= (uint16_t)(llen + 3))) 
                    {
                        uint16_t tl = (buffer[llen + 1] << 8) + buffer[llen + 2];
                        
                        // Validate that topic fits within received packet
                        if ((uint16_t)(llen + 3 + tl) <= len)
                        {
                            memmove(buffer + llen + 2, buffer + llen + 3, tl); /* move topic inside buffer 1 byte to front */
                            buffer[llen + 2 + tl] = 0; /* end the topic as a 'C' string with \x00 */
                            char* topic = (char*)(buffer + llen + 2);
                            // msgId only present for QoS1
                            if ((buffer[0] & 0x06) == MQTTQOS1) 
                            {
                                if ((uint16_t)(llen + 5 + tl) <= len)
                                {
                                    msgId = (buffer[llen + 3 + tl] << 8) + buffer[llen + 4 + tl];
                                    payload = buffer + llen + 5 + tl;
                                    user_callback(topic, payload, len - llen - 5 - tl);

                                    tx_buf[0] = MQTTPUBACK;
                                    tx_buf[1] = 2;
                                    tx_buf[2] = (uint8_t)(msgId >> 8);
                                    tx_buf[3] = (uint8_t)(msgId & 0xFF);
                                    eth_mqtt_write(tx_buf, 4);
                                    lastOutActivity = t;
                                } // if
                            } // if
                            else
                            {
                                payload = buffer + llen + 3 + tl;
                                user_callback(topic, payload, len - llen - 3 - tl);
                            } // else
                        } // if
                    } // if
                } 
                else if (type == MQTTPINGRESP) 
                {
                    pingOutstanding = false;
                } // else if
            } // if
            else if (!mqtt_connected()) 
            {   // readPacket has closed the connection
                return false;
            } // else if
        } // if
        return true;
    } // if
    return false;
} // mqtt_loop()

/*-----------------------------------------------------------------------------
  Purpose  : Checks if both the TCP socket and MQTT session are connected
  Variables: -
  Returns  : false: disconnected, true: connected
  ---------------------------------------------------------------------------*/
bool mqtt_connected(void)
{
    bool rc = eth_mqtt_connected();
    if (!rc && _state == MQTT_CONNECTED) 
    {
        _state = MQTT_DISCONNECTED;
        eth_mqtt_stop();
    } // if
    return rc && (_state == MQTT_CONNECTED);
} // mqtt_connected()

