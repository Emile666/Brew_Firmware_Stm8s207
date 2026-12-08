/*==================================================================
  File Name: mqtt_client.h
  Author   : Emile
  ------------------------------------------------------------------
  Purpose  : This is the header-file for mqtt_client.c
             Original file: PubSubClient.h v2.8 Nick O'Leary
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
#ifndef MQTT_CLIENT_H
#define MQTT_CLIENT_H

#include <stdint.h>
#include <stdbool.h>
#include "socket.h"

// Adjust if needed (128 bytes is sufficient for normal topics/payloads and saves RAM)
#define MQTT_MAX_PACKET_SIZE (256)
#define MQTT_KEEPALIVE       (15)   /* seconds */
#define MQTT_SOCKET_TIMEOUT  (1)    /* seconds */
#define MQTT_MAX_HEADER_SIZE (5)    /* Maximum size of fixed header and variable length size header */
#define MQTT_SOCKET          (3)    /* Use free W5500 socket 3 (0..2 zijn voor UDP/Webserver/DHCP) */

// MQTT Protocol version constant
#define MQTT_VERSION         (4)    /* MQTT 3.1.1 */

// Connection Status codes
#define MQTT_CONNECTION_TIMEOUT     -4
#define MQTT_CONNECTION_LOST        -3
#define MQTT_CONNECT_FAILED         -2
#define MQTT_DISCONNECTED           -1
#define MQTT_CONNECTED               0
#define MQTT_CONNECT_BAD_PROTOCOL    1
#define MQTT_CONNECT_BAD_CLIENT_ID   2
#define MQTT_CONNECT_UNAVAILABLE     3
#define MQTT_CONNECT_BAD_CREDENTIALS 4
#define MQTT_CONNECT_UNAUTHORIZED    5

// MQTT Control Packet types (bits 7..4 of fixed header)
#define MQTTCONNECT     (1 << 4)  /* Client request to connect to Server */
#define MQTTCONNACK     (2 << 4)  /* Connect Acknowledgment */
#define MQTTPUBLISH     (3 << 4)  /* Publish message */
#define MQTTPUBACK      (4 << 4)  /* Publish Acknowledgment */
#define MQTTPUBREC      (5 << 4)  /* Publish Received (assured delivery part 1) */
#define MQTTPUBREL      (6 << 4)  /* Publish Release (assured delivery part 2) */
#define MQTTPUBCOMP     (7 << 4)  /* Publish Complete (assured delivery part 3) */
#define MQTTSUBSCRIBE   (8 << 4)  /* Client Subscribe request */
#define MQTTSUBACK      (9 << 4)  /* Subscribe Acknowledgment */
#define MQTTUNSUBSCRIBE (10 << 4) /* Client Unsubscribe request */
#define MQTTUNSUBACK    (11 << 4) /* Unsubscribe Acknowledgment */
#define MQTTPINGREQ     (12 << 4) /* PING Request */
#define MQTTPINGRESP    (13 << 4) /* PING Response */
#define MQTTDISCONNECT  (14 << 4) /* Client is Disconnecting */
#define MQTTReserved    (15 << 4) /* Reserved */

// MQTT Quality of Service (QoS) flags
#define MQTTQOS0        (0 << 1)
#define MQTTQOS1        (1 << 1)
#define MQTTQOS2        (2 << 1)

// Callback function-type for incoming MQTT messages
typedef void (*mqtt_callback_t)(char* topic, uint8_t* payload, uint16_t length);

// Application-level brewery MQTT functions
void mqtt_publish_task(void);
void mqtt_callback(char *topic, uint8_t *payload, uint16_t length);

// Core MQTT client protocol functions
void mqtt_init(SOCKET sock, const uint8_t* broker_ip, uint16_t port, mqtt_callback_t callback);
bool mqtt_connect(const char* client_id, const char* user, const char* pass,
                  const char* will_topic, uint8_t will_qos, bool will_retain, const char* will_message);
void mqtt_disconnect(void);
bool mqtt_publish(const char* topic, const char* payload, bool retained);
bool mqtt_publish_bytes(const char* topic, const uint8_t* payload, uint16_t plength, bool retained);
bool mqtt_subscribe(const char* topic);
bool mqtt_unsubscribe(const char* topic);
bool mqtt_loop(void);
bool mqtt_connected(void);

#endif // MQTT_CLIENT_H
