/*********************************************************************
 * PROJETO: HID Remapper & System Monitor v1.4
 * HARDWARE: RP2040 (Raspberry Pi Pico) + SSD1306 OLED (I2C)
 * DESCRIÇÃO: Remapeia AltGr+R para \, conta teclas e monitora volume.
 *********************************************************************/

#include "usbh_helper.h"
#include <set>
#include <U8g2lib.h>
#include <Wire.h>

/* --- CONFIGURAÇÕES DE HARDWARE E DISPLAY --- */
U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C u8g2(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);

// Variáveis Globais (Volatile para segurança entre núcleos)
volatile uint32_t g_key_count = 0;
volatile uint8_t  g_volume = 50;
unsigned long last_volume_time = 0;

uint32_t last_activity_time = 0; // Armazena o tempo da última tecla
bool is_dimmed = false;          // Estado atual do brilho
const uint32_t DIM_TIMEOUT = 30000; // Tempo para escurecer (30 segundos)

// Controle de Teclado e LEDs
std::set<uint8_t> keys_already_pressed;
volatile uint8_t dev_addr_keyboard = 0;
volatile uint8_t instance_keyboard = 0;

// Descritor HID: ID 1 para Teclado, ID 2 para Consumidor (Mídia)
uint8_t const desc_hid_report[] = {
  TUD_HID_REPORT_DESC_KEYBOARD(HID_REPORT_ID(1)),
  TUD_HID_REPORT_DESC_CONSUMER(HID_REPORT_ID(2))
};

Adafruit_USBD_HID usb_hid(desc_hid_report, sizeof(desc_hid_report), HID_ITF_PROTOCOL_KEYBOARD, 2, false);

/* --- CORE 1: LÓGICA DE INTERFACE (DISPLAY) --- */

void update_display() {
  u8g2.clearBuffer();
  
  // --- 1. MOLDURA PRINCIPAL ARREDONDADA (A novidade!) ---
  // Desenha um retângulo arredondado nas bordas extremas da tela (0,0 a 127,31)
  u8g2.drawRFrame(0, 0, 128, 32, 3); // x, y, largura, altura, raio do canto

  // --- 2. Topo: Título, Contador e Ícone da Lua ---
  // Ajuste de Y: Descemos o texto 1 pixel (para 11 e 13) para não tocar na borda superior
  
  // Título
  u8g2.setFont(u8g2_font_6x10_tr);
  u8g2.drawStr(4, 11, "KEYS:"); // X=4 para dar um pequeno recuo da borda esquerda
  
  // Contador (Fonte 7x14_mn)
  u8g2.setFont(u8g2_font_7x14_mn);
  char buf_keys[12];
  sprintf(buf_keys, "%lu", g_key_count);
  u8g2.drawStr(38, 13, buf_keys); // X=38 ajustado

  // Ícone da Lua (Se estiver no Modo Noturno)
  if (is_dimmed) {
    // Desenha uma lua simples, recuada 4 pixels da borda direita (X=120)
    u8g2.drawCircle(118, 9, 3); // Círculo principal (Y=9 para centralizar na metade superior)
    u8g2.setDrawColor(0);      // Cor de "apagamento"
    u8g2.drawCircle(116, 7, 3, U8G2_DRAW_ALL); // Recorte da lua
    u8g2.setDrawColor(1);      // Volta a desenhar em branco
  }

  // --- 3. Linha Divisória ---
  // Ajuste de Y: Linha na posição 17, recuada 2 pixels das bordas laterais
  u8g2.drawHLine(2, 17, 124);

  // --- 4. Barra de Volume (Metade inferior) ---
  // Ajuste de Y: Subimos tudo 1 pixel para não tocar na borda inferior
  
  u8g2.setFont(u8g2_font_5x8_tr);
  u8g2.drawStr(4, 29, "VOL"); // X=4 recuado
  
  // Moldura da barra: x=27, y=23, largura=96, altura=7
  u8g2.drawRFrame(27, 23, 96, 7, 2); 
  
  // Preenchimento (map 0-100 para os 92 pixels internos)
  int barWidth = map(g_volume, 0, 100, 0, 92);
  if (barWidth > 0) {
    u8g2.drawRBox(29, 25, barWidth, 3, 1); // Preenchimento mais fino (altura=3)
  }

  u8g2.sendBuffer();
}

void setup1() {
  rp2040_configure_pio_usb();
  Wire.setSDA(4); // Pinos I2C padrão do seu projeto
  Wire.setSCL(5);
  u8g2.begin();

// Aumentar o brilho/contraste para o máximo
  u8g2.setContrast(255);

  USBHost.begin(1);
}

void loop1() {
  USBHost.task();
  
  uint32_t current_time = millis();
  static uint32_t last_key_count_check = 0;

  // 1. Detecta Atividade: Se o contador de teclas mudou, resetamos o tempo e reativamos o brilho
  if (g_key_count != last_key_count_check) {
    last_key_count_check = g_key_count;
    last_activity_time = current_time;
    
    // Se estava "dormindo", acorda instantaneamente
    if (is_dimmed) {
      u8g2.setContrast(255); // Brilho total
      is_dimmed = false;
      
      // Opcional: Um pequeno feedback visual imediato
      u8g2.drawBox(116, 4, 8, 8); 
      u8g2.sendBuffer();
    }
  }

  // 2. Verifica Inatividade: Se passou o tempo limite, reduz o brilho e liga a lua
  if (!is_dimmed && (current_time - last_activity_time > DIM_TIMEOUT)) {
    u8g2.setContrast(5); // Brilho bem baixo (para não incomodar e economizar OLED)
    is_dimmed = true;
  }

  // 3. Atualiza o display periodicamente (a ~20 FPS)
  static uint32_t last_draw = 0;
  if (current_time - last_draw > 50) {
    update_display(); // A Lua já está integrada dentro desta função!
    last_draw = current_time;
  }
}

/* --- CORE 0: LÓGICA DE PROCESSAMENTO E USB DEVICE --- */

void setup() {
  usb_hid.setReportCallback(NULL, set_report_callback);
  usb_hid.begin();
  pinMode(LED_BUILTIN, OUTPUT);
}

void loop() {
  // O Core 0 cuida da comunicação com o PC via TinyUSB
}

// Lógica de contagem de teclas
void process_kbd_report(hid_keyboard_report_t const *report) {
  std::set<uint8_t> keys_in_this_report;
  for (uint8_t i = 0; i < 6; i++) {
    uint8_t key = report->keycode[i];
    if (key != 0) {
      keys_in_this_report.insert(key);
      if (keys_already_pressed.find(key) == keys_already_pressed.end()) {
        g_key_count++;
        keys_already_pressed.insert(key);
      }
    }
  }
  for (auto it = keys_already_pressed.begin(); it != keys_already_pressed.end();) {
    if (keys_in_this_report.find(*it) == keys_in_this_report.end()) {
      it = keys_already_pressed.erase(it);
    } else {
      ++it;
    }
  }
}

void remap_key(hid_keyboard_report_t const *original, hid_keyboard_report_t *remapped) {
  memcpy(remapped, original, sizeof(hid_keyboard_report_t));
  
  bool altGr = (original->modifier & KEYBOARD_MODIFIER_RIGHTALT);

  for (uint8_t i = 0; i < 6; i++) {
    uint8_t key = original->keycode[i];

    // ATALHO 1: AltGr + R -> \ (Já existente)
    if (altGr && key == HID_KEY_R) {
      remapped->modifier &= ~KEYBOARD_MODIFIER_RIGHTALT;
      remapped->keycode[i] = 0x64; // Código do '\'
    }

    // ATALHO 2: AltGr + M -> Ctrl + Shift + M (Mute Teams)
    else if (altGr && key == HID_KEY_M) {
      // Remove o AltGr para não interferir
      remapped->modifier &= ~KEYBOARD_MODIFIER_RIGHTALT; 
      
      // Adiciona os modificadores do Teams
      remapped->modifier |= (KEYBOARD_MODIFIER_LEFTCTRL | KEYBOARD_MODIFIER_LEFTSHIFT);
      
      // A tecla M (HID_KEY_M) já está no report, então apenas mantemos ela lá
    }
  }
}
/* --- CALLBACKS DO HOST USB --- */

void set_report_callback(uint8_t report_id, hid_report_type_t report_type, uint8_t const *buffer, uint16_t bufsize) {
  if (report_type == HID_REPORT_TYPE_OUTPUT && bufsize > 0 && dev_addr_keyboard != 0) {
    uint8_t led_state = buffer[0];
    tuh_hid_set_report(dev_addr_keyboard, instance_keyboard, 0, HID_REPORT_TYPE_OUTPUT, &led_state, 1);
    digitalWrite(LED_BUILTIN, (led_state & KEYBOARD_LED_CAPSLOCK) ? HIGH : LOW);
  }
}

extern "C" {
  void tuh_hid_mount_cb(uint8_t dev_addr, uint8_t instance, uint8_t const *desc_report, uint16_t desc_len) {
    tuh_hid_receive_report(dev_addr, instance);
    if (tuh_hid_interface_protocol(dev_addr, instance) == HID_ITF_PROTOCOL_KEYBOARD) {
      dev_addr_keyboard = dev_addr;
      instance_keyboard = instance;
    }
  }

  void tuh_hid_report_received_cb(uint8_t dev_addr, uint8_t instance, uint8_t const *report, uint16_t len) {
    if (len == sizeof(hid_keyboard_report_t)) {
      hid_keyboard_report_t const *kbd_report = (hid_keyboard_report_t const *)report;
      process_kbd_report(kbd_report);
      hid_keyboard_report_t remapped;
      remap_key(kbd_report, &remapped);
      if (usb_hid.ready()) usb_hid.sendReport(1, &remapped, sizeof(hid_keyboard_report_t));
    } 
    else if (len == 3 && report[0] == 0x03) {
      unsigned long current_time = millis();
      if (current_time - last_volume_time > 50) { // Filtro anti-disparo
        int temp_vol = (int)g_volume;
        if (report[1] == 0xE9) temp_vol += 2;
        else if (report[1] == 0xEA) temp_vol -= 2;
        
        if (temp_vol > 100) temp_vol = 100;
        if (temp_vol < 0) temp_vol = 0;
        g_volume = (uint8_t)temp_vol;
        last_volume_time = current_time;
      }
      uint8_t media_data[2] = {report[1], report[2]};
      if (usb_hid.ready()) usb_hid.sendReport(2, media_data, 2);
    }
    tuh_hid_receive_report(dev_addr, instance);
  }
}