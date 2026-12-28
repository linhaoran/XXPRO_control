#pragma once
#include "lights.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#ifndef LIGHT_PIN
#if CONFIG_IDF_TARGET_ESP32S3
#define LIGHT_PIN 48
#elif CONFIG_IDF_TARGET_ESP32C3
// SuperMini onboard blue LED, active low.
#define LIGHT_PIN 8
#define LIGHT_MONO 1
#else
#define LIGHT_PIN -1
#endif
#endif
#ifndef LIGHT_LEVEL
#define LIGHT_LEVEL 26
#endif
static lights_t led;
static bool available;
#ifndef LIGHT_MONO
static spi_device_handle_t pixel;
static spi_transaction_t transfer;
static uint8_t frame[11];
static bool pending;
static int64_t submitted;
// 2.5 MHz, MSB first. A low byte at each edge keeps MOSI idle low.
static void pack_led(unsigned rgb){
    unsigned grb=((rgb&0xff00)<<8)|((rgb>>16)<<8)|(rgb&255);
    memset(frame,0,sizeof(frame));
    for(unsigned i=0;i<24;i++){
        unsigned bit=8+i*3;
        frame[bit/8]|=0x80u>>(bit%8);
        if(grb&(1u<<(23-i))){
            bit++;
            frame[bit/8]|=0x80u>>(bit%8);
        }
    }
}
#endif
static void show(unsigned rgb){
    static unsigned prev=0xffffffff;
    if(!available) return;
#ifdef LIGHT_MONO
    if(rgb!=prev) gpio_set_level(LIGHT_PIN,!rgb);
#else
    if(pending){
        spi_transaction_t *done=NULL;
        esp_err_t rc=spi_device_get_trans_result(pixel,&done,0);
        if(rc==ESP_ERR_TIMEOUT && millis()-submitted<500) return;
        if(rc!=ESP_OK||done!=&transfer){
            available=false;
            ESP_LOGW("XXPRO","LED SPI completion failed rc=%d",rc);
            return;
        }
        pending=false;
    }
    if(rgb==prev) return;
    pack_led(rgb);
    transfer.length=8*sizeof(frame);
    transfer.tx_buffer=frame;
    esp_err_t rc=spi_device_queue_trans(pixel,&transfer,0);
    if(rc!=ESP_OK){
        available=false;
        ESP_LOGW("XXPRO","LED SPI queue failed rc=%d",rc);
        return;
    }
    pending=true;submitted=millis();
#endif
    prev=rgb;
}
static void light_init(void){
    if(LIGHT_PIN<0||!LIGHT_LEVEL) return;
    led.boot=millis();
#ifdef LIGHT_MONO
    available=gpio_set_direction(LIGHT_PIN,GPIO_MODE_OUTPUT)==ESP_OK;
#else
    spi_bus_config_t bus={.mosi_io_num=LIGHT_PIN,.miso_io_num=-1,.sclk_io_num=-1,
        .quadwp_io_num=-1,.quadhd_io_num=-1,.max_transfer_sz=16};
    spi_device_interface_config_t cfg={.clock_speed_hz=2500000,.spics_io_num=-1,
        .flags=SPI_DEVICE_HALFDUPLEX,.queue_size=1};
    esp_err_t rc=spi_bus_initialize(SPI2_HOST,&bus,SPI_DMA_DISABLED);
    if(rc==ESP_OK) rc=spi_bus_add_device(SPI2_HOST,&cfg,&pixel);
    if(rc!=ESP_OK){ESP_LOGW("XXPRO","LED SPI init rc=%d",rc);return;}
    available=true;
#endif
    if(!available){ESP_LOGW("XXPRO","LED unavailable");return;}
#ifdef LIGHT_MONO
    ESP_LOGI("XXPRO","LED GPIO%d active low",LIGHT_PIN);
#else
    ESP_LOGI("XXPRO","LED GPIO%d level=%d spi-v4 white/red/green/blue",LIGHT_PIN,LIGHT_LEVEL);
#endif
    show(LIGHT_LEVEL*0x010101);
}
