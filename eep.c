/*==================================================================
  File Name: eep.c
  Author   : Emile
  ------------------------------------------------------------------
  Purpose  : This files contains the EEPROM related functions 
             for the STM8 uC.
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
#include <stdio.h>
#include "eep.h"

extern bool    ethernet_WIZ550i;
extern bool    delayed_start_enable; // true = delayed start is enabled
extern uint8_t enable_webserver;     // 1 = webserver is enabled
extern uint8_t enable_mqtt;          // 1 = MQTT is enabled
extern char    mqtt_user[20];        // mqtt username for MQTT broker login
extern char    mqtt_pass[20];        // mqtt password for MQTT broker login
extern char    mqtt_brew[20];        // mqtt unique brewery name: 'brewery' + HW_ID
extern char    mqtt_name[20];        // mqtt unique name: 'Brew_STM8S207_' + HW_ID

/*-----------------------------------------------------------------------------
  Purpose  : This function reads a (8-bit) value from the STM8 EEPROM.
  Variables: eep_address: the index number within the EEPROM. An index number
                          is the n-th 16-bit variable within the EEPROM.
  Returns  : the (8-bit value)
  ---------------------------------------------------------------------------*/
uint8_t eep_read8(uint8_t eep_address)
{
    uint8_t data;
    
    char    *address = (char *)EEP_BASE_ADDR; // EEPROM base address.
    address += eep_address;                   // add offset
    data     = *address;                      // read byte
    return data;
} // eep_read8()

/*-----------------------------------------------------------------------------
  Purpose  : This function reads a (16-bit) value from the STM8 EEPROM.
  Variables: eep_address: the index number within the EEPROM. An index number
                          is the n-th 16-bit variable within the EEPROM.
  Returns  : the (16-bit value)
  ---------------------------------------------------------------------------*/
uint16_t eep_read16(uint8_t eep_address)
{
    uint16_t data;
    
    char    *address = (char *)EEP_BASE_ADDR; // EEPROM base address.
    address += eep_address;                   // add offset
    data     = *address++;                    // read MSB first
    data   <<= 8;                             // SHL 8
    data    |= *address;                      // read LSB
    return data;                              // Return result
} // eep_read16()

/*-----------------------------------------------------------------------------
  Purpose  : This function writes a (8-bit) value to the STM8 EEPROM.
  Variables: eep_address: the index number within the EEPROM. An index number
                          is the n-th 16-bit variable within the EEPROM.
             data       : 8-bit value to write to the EEPROM
  Returns  : -
  ---------------------------------------------------------------------------*/
void eep_write8(uint8_t eep_address,uint8_t data)
{
    char *address = (char *)EEP_BASE_ADDR; //  EEPROM base address.

    // Avoid unnecessary EEPROM writes
    if (data == eep_read8(eep_address)) return;

    address += eep_address; // add offset
    FLASH_DUKR = 0xAE;      // unlock EEPROM
    FLASH_DUKR = 0x56;
    while (!FLASH_IAPSR_DUL) ; // wait until EEPROM is unlocked
    *address   = (uint8_t)(data & 0xFF); // write it
    FLASH_IAPSR_DUL = 0;    // write-protect EEPROM again
} // eep_write8()

/*-----------------------------------------------------------------------------
  Purpose  : This function writes a (16-bit) value to the STM8 EEPROM.
  Variables: eep_address: the index number within the EEPROM. An index number
                          is the n-th 16-bit variable within the EEPROM.
             data       : 16-bit value to write to the EEPROM
  Returns  : -
  ---------------------------------------------------------------------------*/
void eep_write16(uint8_t eep_address,uint16_t data)
{
    char *address = (char *)EEP_BASE_ADDR; //  EEPROM base address.

    // Avoid unnecessary EEPROM writes
    if (data == eep_read16(eep_address)) return;

    address += eep_address; // add offset
    FLASH_DUKR = 0xAE;      // unlock EEPROM
    FLASH_DUKR = 0x56;
    while (!FLASH_IAPSR_DUL) ; // wait until EEPROM is unlocked
    *address++ = (uint8_t)((data >> 8) & 0xFF); // write MSB
    *address   = (uint8_t)(data & 0xFF);        // write LSB
    FLASH_IAPSR_DUL = 0;    // write-protect EEPROM again
} // eep_write16()

/*-----------------------------------------------------------------------------
  Purpose  : This function is called at power-up and initialises
             eeprom related variables
  Variables: -
  Returns  : -
  ---------------------------------------------------------------------------*/
void check_and_init_eeprom(void)
{
    uint8_t x;
    
    x = eep_read8(EEPARB_INIT);
    if (x == NO_INIT)
    {
        eep_write8(EEPARB_INIT  , 0x01);         // Eeprom init. flag
        eep_write8(EEPARB_ETHUSB, USE_USB);      // Default: Use USB
        eep_write8(EEPARB_HW_ID, 0x01);          // PCB HW ID number
        eep_write8(EEPARB_MQTT_ENABLE,0);        // disable MQTT client
        eep_write8(EEPARB_WEBSERVER,0);          // disable webserver
    } // if
    enable_webserver = eep_read8(EEPARB_WEBSERVER);
    enable_mqtt      = eep_read8(EEPARB_MQTT_ENABLE);
} // check_and_init_eeprom()

/*-----------------------------------------------------------------------------
  Purpose  : This function reads a number of MQTT strings from eeprom.
  Variables: -
  Returns  : -
  ---------------------------------------------------------------------------*/
void read_mqtt_strings(void)
{
  uint8_t i = 0;
  char    ch;
  
  while ((i < 16) && ((ch = eep_read8(EEPARB_MQTT_USER+i)) != '\0'))
  {
    mqtt_user[i++] = ch;
  } // while
  mqtt_user[i] = '\0'; // terminate string
  i = 0;
  while ((i < 16) && ((ch = eep_read8(EEPARB_MQTT_PASSWORD+i)) != '\0'))
  {
    mqtt_pass[i++] = ch;
  } // while
  mqtt_pass[i] = '\0'; // terminate string
  sprintf(mqtt_brew,"brewery%d/"      ,eep_read8(EEPARB_HW_ID));
  sprintf(mqtt_name,"Brew_STM8S207_%d",eep_read8(EEPARB_HW_ID));
} // read_mqtt_strings()

/*-----------------------------------------------------------------------------
  Purpose  : This function reads ETH and MQTT data from eeprom
  Variables: -
  Returns  : -
  ---------------------------------------------------------------------------*/
void read_eeprom_parameters(void)
{
    if (eep_read8(EEPARB_ETHUSB) == USE_ETH)
         ethernet_WIZ550i = true;
    else ethernet_WIZ550i = false;
    read_mqtt_strings(); // MQTT username & password
} // read_eeprom_parameters()

/*-----------------------------------------------------------------------------
  Purpose  : This function write ETH data to eeprom
  Variables: -
  Returns  : -
  ---------------------------------------------------------------------------*/
void write_eeprom_parameters(void)
{
    if (ethernet_WIZ550i)
         eep_write8(EEPARB_ETHUSB, USE_ETH);
    else eep_write8(EEPARB_ETHUSB, USE_USB);
} // write_eeprom_parameters()
