/*==================================================================
  File Name: mqtt_client.c
  Author   : Emile
  ------------------------------------------------------------------
  Purpose  : This is the header-file for mqtt_client.c.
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
#include "misc.h"  /* needed for temp87tos() */
#include "command_interpreter.h" // needed for process_pwm_signal()
#include "max7219.h"
#include "pwm.h"

extern uint8_t  hlt_elec1_pwm;
extern uint8_t  hlt_elec2_pwm;
extern uint8_t  hlt_elec3_pwm;
extern uint8_t  bk_elec1_pwm;
extern uint8_t  bk_elec2_pwm;
extern uint8_t  bk_elec3_pwm;
extern uint8_t  hlt_gas_pwm;          // duty-cycle for gas-burner HLT
extern uint8_t  bk_gas_pwm;           // duty-cycle for gas-burner Boil-kettle
extern bool     delayed_start_enable; // true = delayed start is enabled
extern uint8_t  delayed_start_std;    // std number, start in INIT state
extern uint16_t delayed_start_timer1; // actual counter (in 2-sec ticks -> /30 = min)
extern uint16_t delayed_start_time;   // total time (in 2-sec ticks -> /30 = min)
extern uint8_t  phases_present;       // bit 0: Phase 1 (always set), bit 1: Phase L2, bit 2: Phase L3

extern int16_t  thlt_temp_87;       // THLT Temperature in °C * 128
extern int16_t  tmlt_temp_87;       // TMLT Temperature in °C * 128
extern int16_t  thlt_ow_87;         // THLT Temperature in °C * 128
extern int16_t  thlt_ow2_87;        // THLT Temperature from 2nd DS18B20 in °C * 128
extern int16_t  tmlt_ow_87;         // TMLT Temperature in °C * 128
extern int16_t  tmlt_ow2_87;        // TMLT Temperature from 2nd DS18B20 in °C * 128
extern int16_t  tcfc_temp_87;       // TCFC Temperature in °C * 128
extern int16_t  tboil_temp_87;      // TBOIL Temperature in °C * 128
extern uint8_t  thlt_err;
extern uint8_t  thlt_ow_err;
extern uint8_t  thlt_ow2_err;
extern uint8_t  tmlt_err;
extern uint8_t  tmlt_ow_err;
extern uint8_t  tmlt_ow2_err;
extern uint8_t  tboil_err;
extern uint8_t  tcfc_err;
extern uint16_t lm35_temp;     // LM35 Temperature in E-2 °C
extern uint32_t flow_hlt_mlt;  // Flow 1
extern uint32_t flow_mlt_boil; // Flow 2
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
char            mqtt_user[20]; // mqtt username for MQTT broker login
char            mqtt_pass[20]; // mqtt password for MQTT broker login
char            mqtt_name[20]; // mqtt unique name: 'Brew_STM8S207_' + HW_ID
char            mqtt_brew[20]; // mqtt unique brewery name: 'brewery' + HW_ID

/*------------------------------------------------------------------
  Purpose  : This function sends entities with their values to the MQTT broker.
  Variables: -
  Returns  : -
  ------------------------------------------------------------------*/
void mqtt_publish_task(void)
{
    static uint8_t step = 0;
    char val_str[16];
    uint8_t hp; // HLT percentage
    uint8_t bp; // BK  percentage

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
            hp = max_u8(max_u8(hlt_elec1_pwm, hlt_elec2_pwm),
                        max_u8(hlt_elec3_pwm, hlt_gas_pwm));
            sprintf(val_str, "%u", hp);
            mqtt_publish("brewery/hlt/pwr/state", val_str, true);
            break;
        case 14: 
            bp = max_u8(max_u8(bk_elec1_pwm, bk_elec2_pwm),
                        max_u8(bk_elec3_pwm, bk_gas_pwm));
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
    } // switch
    if (++step > 19) step = 0;
} // mqtt_publish_task()

/*------------------------------------------------------------------
  Purpose  : Callback function called when an MQTT message arrives
             from Home Assistant.
  Variables: topic   : null-terminated topic string
             payload : byte array with message (NOT null-terminated!)
             length  : length of payload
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
    turn_on = (strcmp(cmd_buf, "ON") == 0);
    // 1. Direct e-brew commando ("brewery/cmd")
    if (strncmp(topic, "brewery/pumps/p", 15) == 0)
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
    // 3. Magneetkleppen ("brewery/valves/v1/set" .. "v8/set")
    else if (strncmp(topic, "brewery/valves/v", 16) == 0)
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
    // 4. HLT Verwarming ("brewery/hlt/g/set", "e1/set", "e2/set", "e3/set")
    else if (strncmp(topic, "brewery/hlt/", 12) == 0)
    {
        uint8_t h_mask = (HLT_230Vb ? 1 : 0) | (hlt_elec1_pwm > 0 ? 4 : 0) |
                         (hlt_elec2_pwm > 0 ? 8 : 0) | (hlt_elec3_pwm > 0 ? 16 : 0);
        
        pwr = max_u8(max_u8(hlt_elec1_pwm, hlt_elec2_pwm),
                     max_u8(hlt_elec3_pwm, hlt_gas_pwm));
        if (strncmp(&topic[12], "pwr/set", 7) == 0)
        {
            char st_str[6];
            pwr = (uint8_t)atoi(cmd_buf);
            if (pwr > 100) pwr = 100;

            // Pas het nieuwe percentage direct toe op de actieve HLT-elementen
            process_pwm_signal(PWM_HLT, pwr, h_mask);

            // Bevestig de nieuwe waarde terug aan Home Assistant
            sprintf(st_str, "%u", pwr);
            mqtt_publish("brewery/hlt/pwr/state", st_str, true);
        } // if
        else
        {
          uint8_t bit = 0;
          const char *st_topic = NULL;

          if      (strncmp(&topic[12], "g/set",  5) == 0) { bit = 1;  st_topic = "brewery/hlt/g/state";  }
          else if (strncmp(&topic[12], "e1/set", 6) == 0) { bit = 4;  st_topic = "brewery/hlt/e1/state"; }
          else if (strncmp(&topic[12], "e2/set", 6) == 0) { bit = 8;  st_topic = "brewery/hlt/e2/state"; }
          else if (strncmp(&topic[12], "e3/set", 6) == 0) { bit = 16; st_topic = "brewery/hlt/e3/state"; }

          if (bit > 0)
          {
              if (turn_on) h_mask |= bit; else h_mask &= ~bit;
              // Gebruik huidig max percentage (of bijv. 100% als hij nog op 0 stond)
              uint8_t pwr = hlt_elec1_pwm ? hlt_elec1_pwm : (hlt_elec2_pwm ? hlt_elec2_pwm : (hlt_elec3_pwm ? hlt_elec3_pwm : (hlt_gas_pwm ? hlt_gas_pwm : 100)));
              process_pwm_signal(PWM_HLT, turn_on ? pwr : (h_mask ? pwr : 0), h_mask);
              mqtt_publish(st_topic, turn_on ? "ON" : "OFF", true);
          } // if
        } // else
    } // else if
    // 5. Boil Kettle Verwarming ("brewery/bk/g/set", "e1/set", "e2/set", "e3/set")
    else if (strncmp(topic, "brewery/bk/", 11) == 0)
    {
        uint8_t b_mask = (BOIL_230Vb ? 1 : 0) | (bk_elec1_pwm > 0 ? 4 : 0) |
                         (bk_elec2_pwm > 0 ? 8 : 0) | (bk_elec3_pwm > 0 ? 16 : 0);

        pwr = max_u8(max_u8(bk_elec1_pwm, bk_elec2_pwm),
                     max_u8(bk_elec3_pwm, bk_gas_pwm));
        if (strncmp(&topic[11], "pwr/set", 7) == 0)
        {
            char st_str[6];
            pwr = (uint8_t)atoi(cmd_buf);
            if (pwr > 100) pwr = 100;

            // Pas het nieuwe percentage direct toe op de actieve BK-elementen
            process_pwm_signal(PWM_BK, pwr, b_mask);

            // Bevestig de nieuwe waarde terug aan Home Assistant
            sprintf(st_str, "%u", pwr);
            mqtt_publish("brewery/bk/pwr/state", st_str, true);
        } // if
        else
        {
          uint8_t bit = 0;
          const char *st_topic = NULL;

          if      (strncmp(&topic[11], "g/set",  5) == 0) { bit = 1;  st_topic = "brewery/bk/g/state";  }
          else if (strncmp(&topic[11], "e1/set", 6) == 0) { bit = 4;  st_topic = "brewery/bk/e1/state"; }
          else if (strncmp(&topic[11], "e2/set", 6) == 0) { bit = 8;  st_topic = "brewery/bk/e2/state"; }
          else if (strncmp(&topic[11], "e3/set", 6) == 0) { bit = 16; st_topic = "brewery/bk/e3/state"; }

          if (bit > 0)
          {
              if (turn_on) b_mask |= bit; else b_mask &= ~bit;
              uint8_t pwr = bk_elec1_pwm ? bk_elec1_pwm : (bk_elec2_pwm ? bk_elec2_pwm : (bk_elec3_pwm ? bk_elec3_pwm : (bk_gas_pwm ? bk_gas_pwm : 100)));
              process_pwm_signal(PWM_BK, turn_on ? pwr : (b_mask ? pwr : 0), b_mask);
              mqtt_publish(st_topic, turn_on ? "ON" : "OFF", true);
          } // if
        } // else
    } // else if
    // 6. Delayed Start ("brewery/delay/time/set" en "brewery/delay/enable/set")
    else if (strncmp(topic, "brewery/delay/", 14) == 0)
    {
        if (strncmp(&topic[14], "time/set", 8) == 0)
        {
            char st_str[8];
            uint16_t mins = (uint16_t)atoi(cmd_buf);
            if (mins < 1) mins = 1;
            if (mins > 1440) mins = 1440;

            delayed_start_time = mins * 30;
            sprintf(st_str, "%u", mins);
            mqtt_publish("brewery/delay/time/state", st_str, true);
        } // if
        else if (strncmp(&topic[14], "enable/set", 10) == 0)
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
  Purpose  : Establishes a TCP connection
  Variables: ip: the ip-address of the MQTT broker
             port: the port to connect to  
  Returns  : false: error, true: ok!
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
  Purpose  : Shows if a connection is made
  Variables: -
  Returns  : false: not connected, true: connected!
  ---------------------------------------------------------------------------*/
bool eth_mqtt_connected(void)
{
    uint8_t s = socketStatus(mqtt_sock);
    return (s == SnSR_ESTABLISHED || (s == SnSR_CLOSE_WAIT && recvAvailable(mqtt_sock) > 0));
} // eth_mqtt_connected()

/*-----------------------------------------------------------------------------
  Purpose  : closes a connection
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
  Purpose  : write data to the MQTT broker
  Variables: buf: the buffer that contains the data to write
             len: the number of bytes to write
  Returns  : -
  ---------------------------------------------------------------------------*/
uint16_t eth_mqtt_write(const uint8_t* buf, uint16_t len) 
{
    return send(mqtt_sock, buf, len);
} // eth_mqtt_write()

/*-----------------------------------------------------------------------------
  Purpose  : checks if data is available from the MQTT broker
  Variables: -
  Returns  : true: data is available, false: no data available
  ---------------------------------------------------------------------------*/
uint16_t eth_mqtt_available(void) 
{
    int16_t avail = recvAvailable(mqtt_sock);
    return (avail > 0) ? (uint16_t)avail : 0;
} // eth_mqtt_available()

/*-----------------------------------------------------------------------------
  Purpose  : reads 1 byte from the MQTT broke
  Variables: -
  Returns  : -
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
  Purpose  : write data into a string with the number of bytes (MSB, LSB) 
             preceding the data
  Variables: buf: the buffer that contains the data to write
             len: the number of bytes to write
  Returns  : The number of bytes written including the 2 bytes for string len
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
  Purpose  : This function builds a MQTT protocol header
  Variables: header:
             buf: the buffer that contains the data to write
             length: the number of bytes to write
  Returns  : The number of bytes written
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

    buf[4-llen] = header;
    for (uint8_t i = 0; i < llen; i++) 
    {
        buf[MQTT_MAX_HEADER_SIZE - llen + i] = lenBuf[i];
    } // for i
    return llen + 1;
} // build_header()

/*-----------------------------------------------------------------------------
  Purpose  : This function writes a MQTT packet with the header included
  Variables: header:
             buf: the buffer that contains the data to write
             length: the number of bytes to write
  Returns  : The number of bytes written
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
  Purpose  : This function reads a byte from the MQTT broker into *result
  Variables: *result: the byte read is stored here
  Returns  : false: nothing read, true: bytes was successfully read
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
  Purpose  : This function reads a MQTT packet with the header included
  Variables: header:
             buf: the buffer that contains the data to write
             lengthLength: ?
  Returns  : The number of bytes written
  ---------------------------------------------------------------------------*/
uint32_t read_packet(uint8_t* lengthLength) 
{
    uint16_t len = 0;
    if (!read_byte(&buffer[len++])) return 0;

    bool isPublish = (buffer[0] & 0xF0) == MQTTPUBLISH;
    uint32_t multiplier = 1;
    uint32_t length = 0;
    uint8_t  digit = 0;
    uint16_t skip = 0;
    uint8_t  start = 0;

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

    if (isPublish) 
    {   // Read in topic length to calculate bytes to skip over for Stream writing
        if (!read_byte(&buffer[len++])) return 0;
        if (!read_byte(&buffer[len++])) return 0;
        skip = (buffer[*lengthLength + 1] << 8) + buffer[*lengthLength + 2];
        start = 2;
        if (buffer[0] & MQTTQOS1) 
        {   // skip message id
            skip += 2;
        } // if
    } // if

    for (uint32_t i = start; i < length; i++) 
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
  Purpose  : This function inits the MQTT protocol
  Variables: sock: the W5500 socket register to use for the MQTT protocol
             broker_ip: the IP address of the MQTT broker
             port: the outgoing local port
             callback: the callback function
  Returns  : The number of bytes written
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
  Purpose  : This function eastblished a TCP connection for the MQTT protocol
  Variables: client_id:
             user:
             pass:
             will_topic: 
             will_qos:
             will_retain:
             will_messages:
  Returns  : false: no connection, true: connection established
  ---------------------------------------------------------------------------*/
bool mqtt_connect(const char* client_id, const char* user, const char* pass,
                  const char* will_topic, uint8_t will_qos, bool will_retain, const char* will_message) 
{
    if (!mqtt_connected()) 
    {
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
                length = write_string(will_message, buffer, length);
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
  Purpose  : This function disconnects from the MQTT broker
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
  Purpose  : This function publishes mqtt entities to the MQTT broker
  Variables: topic: the topic string, such as 'flows/f4'
             payload: the buffer that contains the data to write, e.g. "ON"
             retained: true: static topic, false: updated all the time
  Returns  : false: publish error, true: success
  ---------------------------------------------------------------------------*/
bool mqtt_publish(const char* topic, const char* payload, bool retained) 
{
    return mqtt_publish_bytes(topic, (const uint8_t*)payload, strlen(payload), retained);
} // mqtt_publish()

/*-----------------------------------------------------------------------------
  Purpose  : This function publishes mqtt entities to the MQTT broker
  Variables: topic:
             payload: the buffer that contains the data to write
             plength: the number of bytes to publish
             retained: the number of bytes to write
  Returns  : false: publish error, true: success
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
  Purpose  : 
  Variables: topic:
  Returns  : false, true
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
  Purpose  : 
  Variables: topic:
  Returns  : false, true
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
  Purpose  : This is the main MQTT loop
  Variables: -
  Returns  : false: not connected, true: still connected
  ---------------------------------------------------------------------------*/
bool mqtt_loop(void) 
{
    if (mqtt_connected()) 
    {
        uint32_t t = millis();

        // Check if it is time for a Keep-Alive ping
        if ((t - lastInActivity > (uint32_t)MQTT_KEEPALIVE * 1000UL) ||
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
                buffer[0] = MQTTPINGREQ;
                buffer[1] = 0;
                eth_mqtt_write(buffer, 2);
                lastOutActivity = t;
                lastInActivity = t;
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
                    if (user_callback != NULL) 
                    {
                        uint16_t tl = (buffer[llen + 1] << 8) + buffer[llen + 2];
                        memmove(buffer + llen + 2, buffer + llen + 3, tl); /* move topic inside buffer 1 byte to front */
                        buffer[llen + 2 + tl] = 0; /* end the topic as a 'C' string with \x00 */
                        char* topic = (char*)(buffer + llen + 2);
                        // msgId only present for QOS>0
                        if ((buffer[0] & 0x06) == MQTTQOS1) 
                        {
                            msgId = (buffer[llen + 3 + tl] << 8) + buffer[llen + 4 + tl];
                            payload = buffer + llen + 5 + tl;
                            user_callback(topic, payload, len - llen - 5 - tl);

                            buffer[0] = MQTTPUBACK;
                            buffer[1] = 2;
                            buffer[2] = (uint8_t)(msgId >> 8);
                            buffer[3] = (uint8_t)(msgId & 0xFF);
                            eth_mqtt_write(buffer, 4);
                            lastOutActivity = t;
                        } // if
                        else
                        {
                            payload = buffer + llen + 3 + tl;
                            user_callback(topic, payload, len - llen - 3 - tl);
                        } // else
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
  Purpose  : This function checks if the MQTT connection is still alive
  Variables: -
  Returns  : false: not connected, true: still connected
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

