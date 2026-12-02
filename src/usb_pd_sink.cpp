#include <Arduino.h>
#include <Wire.h>
#include "usb_pd_sink.h"
#include "stm32g4xx_ll_ucpd.h"

// This board connects the STM32G474 UCPD1 CC pins through a TCPP03-M20.
// The TCPP03 only protects the CC/VBUS path and controls the consumer FET;
// all USB PD messages are sent and received by UCPD1 itself.
namespace {
constexpr uint8_t TCPP_ADDRESS = 0x34; // I2C_ADD is grounded (7-bit address).
constexpr uint8_t TCPP_REG0 = 0x00;
constexpr uint8_t TCPP_NORMAL_GDC_ON = 0x10; // PM2:PM1=01, GDC=0.
constexpr uint32_t ATTACH_DEBOUNCE_MS = 100;
constexpr uint32_t RESPONSE_TIMEOUT_MS = 500;

enum class State : uint8_t { detached, attached, waitAccept, waitPsRdy, ready };
volatile State state = State::detached;
volatile bool txBusy = false;
volatile bool txFailed = false;
volatile bool hardReset = false;
volatile uint8_t rxScratchLength = 0;
volatile uint8_t txLength = 0;
volatile uint8_t txIndex = 0;
volatile uint8_t activeCc = 0;
uint8_t rxScratch[32];
uint8_t rxQueue[4][32];
uint8_t rxQueueLength[4];
volatile uint8_t rxHead = 0;
volatile uint8_t rxTail = 0;
uint8_t txMessage[6];
volatile uint8_t nextTxId = 0;
volatile bool awaitingTxGoodCrc = false;
uint8_t lastRxId = 0xff;
uint8_t specRevision = 1; // USB PD 2.0 until Source_Capabilities says otherwise.
uint8_t selectedPosition = 0;
uint16_t selectedVoltage = 0;
uint16_t selectedCurrent = 0;
uint16_t contractVoltage = 0;
uint16_t contractCurrent = 0;
uint32_t attachSince = 0;
uint32_t stateSince = 0;
uint32_t lastGetCaps = 0;
uint8_t requestRetries = 0;
bool initialized = false;
bool softResetAcceptPending = false;

uint16_t header(uint8_t type, uint8_t objects, uint8_t id, uint8_t revision) {
  return uint16_t(type | (revision << 6) | (id << 9) | (objects << 12));
}

uint32_t read32(const uint8_t *bytes) {
  return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) |
         (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
}

// Called with the UCPD interrupt masked or from its interrupt handler.
bool startTx(uint16_t h, uint32_t data, uint8_t objects) {
  if (txBusy) return false;
  txLength = 2 + 4 * objects;
  txIndex = 0;
  txMessage[0] = uint8_t(h);
  txMessage[1] = uint8_t(h >> 8);
  if (objects) {
    for (uint8_t i = 0; i < 4; ++i) txMessage[2 + i] = uint8_t(data >> (8 * i));
  }
  txFailed = false;
  txBusy = true;
  UCPD1->ICR = UCPD_ICR_TXMSGSENTCF | UCPD_ICR_TXMSGDISCCF |
                UCPD_ICR_TXMSGABTCF | UCPD_ICR_TXUNDCF;
  LL_UCPD_WriteTxOrderSet(UCPD1, LL_UCPD_ORDERED_SET_SOP);
  LL_UCPD_SetTxMode(UCPD1, LL_UCPD_TXMODE_NORMAL);
  LL_UCPD_WriteTxPaySize(UCPD1, txLength);
  UCPD1->IMR |= UCPD_IMR_TXISIE | UCPD_IMR_TXMSGSENTIE |
                UCPD_IMR_TXMSGDISCIE | UCPD_IMR_TXMSGABTIE | UCPD_IMR_TXUNDIE;
  LL_UCPD_SendMessage(UCPD1);
  return true;
}

bool send(uint8_t type, uint8_t objects = 0, uint32_t data = 0) {
  NVIC_DisableIRQ(UCPD1_IRQn);
  const bool sent = startTx(header(type, objects, nextTxId, specRevision), data, objects);
  NVIC_EnableIRQ(UCPD1_IRQn);
  if (sent) awaitingTxGoodCrc = true;
  return sent;
}

void detect() {
  LL_UCPD_RxDisable(UCPD1);
  LL_UCPD_TypeCDetectionCC1Disable(UCPD1);
  LL_UCPD_TypeCDetectionCC2Disable(UCPD1);
  LL_UCPD_SetccEnable(UCPD1, LL_UCPD_CCENABLE_NONE);
  LL_UCPD_SetSNKRole(UCPD1);
  LL_UCPD_SetccEnable(UCPD1, LL_UCPD_CCENABLE_CC1CC2);
  LL_UCPD_TypeCDetectionCC1Enable(UCPD1);
  LL_UCPD_TypeCDetectionCC2Enable(UCPD1);
  UCPD1->ICR = 0xffffffffu;
  UCPD1->IMR = UCPD_IMR_TYPECEVT1IE | UCPD_IMR_TYPECEVT2IE;
  activeCc = 0;
  state = State::detached;
  rxHead = rxTail = 0;
  rxScratchLength = 0;
  txBusy = false;
  nextTxId = 0;
  awaitingTxGoodCrc = false;
  lastRxId = 0xff;
  selectedPosition = 0;
  selectedVoltage = selectedCurrent = 0;
  contractVoltage = contractCurrent = 0;
  attachSince = 0;
  lastGetCaps = 0;
  requestRetries = 0;
  softResetAcceptPending = false;
}

void attach(uint8_t cc) {
  activeCc = cc;
  LL_UCPD_SetccEnable(UCPD1, LL_UCPD_CCENABLE_NONE);
  LL_UCPD_SetCCPin(UCPD1, cc == 1 ? LL_UCPD_CCPIN_CC1 : LL_UCPD_CCPIN_CC2);
  LL_UCPD_SetccEnable(UCPD1, cc == 1 ? LL_UCPD_CCENABLE_CC1 : LL_UCPD_CCENABLE_CC2);
  LL_UCPD_SetRxMode(UCPD1, LL_UCPD_RXMODE_NORMAL);
  LL_UCPD_RxEnable(UCPD1);
  UCPD1->ICR = 0xffffffffu;
  UCPD1->IMR = UCPD_IMR_RXNEIE | UCPD_IMR_RXMSGENDIE |
                UCPD_IMR_RXORDDETIE | UCPD_IMR_RXHRSTDETIE |
                UCPD_IMR_RXOVRIE | UCPD_IMR_TYPECEVT1IE | UCPD_IMR_TYPECEVT2IE;
  state = State::attached;
  stateSince = millis();
  lastGetCaps = stateSince;
}

bool ccOpen() {
  return activeCc == 1 ? LL_UCPD_GetTypeCVstateCC1(UCPD1) == LL_UCPD_SNK_CC1_VOPEN
       : activeCc == 2 ? LL_UCPD_GetTypeCVstateCC2(UCPD1) == LL_UCPD_SNK_CC2_VOPEN : true;
}

bool requestSelected() {
  if (!selectedPosition || txBusy) return false;
  // Fixed supply RDO: object position, operating current, maximum current.
  // Never ask for more than 3 A, even if the source PDO advertises 5 A.
  const uint32_t current10mA = selectedCurrent / 10;
  const uint32_t rdo = (uint32_t(selectedPosition) << 28) |
                       (current10mA << 10) | current10mA;
  if (!send(2, 1, rdo)) return false;
  state = State::waitAccept;
  stateSince = millis();
  return true;
}

void processMessage(const uint8_t *message, uint8_t length) {
  if (length < 2) return;
  const uint16_t h = uint16_t(message[0]) | (uint16_t(message[1]) << 8);
  const uint8_t type = h & 31;
  const uint8_t objects = (h >> 12) & 7;
  const uint8_t id = (h >> 9) & 7;
  if (objects == 0 && type == 1) { // GoodCRC confirms our last non-GoodCRC message.
    if (awaitingTxGoodCrc && id == nextTxId) {
      awaitingTxGoodCrc = false;
      nextTxId = (nextTxId + 1) & 7;
    }
    return;
  }
  if ((h & 0x8000u) || objects * 4 + 2 > length) return;
  if (id == lastRxId && !(objects == 0 && type == 13)) return;
  lastRxId = id;
  specRevision = ((h >> 6) & 3) < 2 ? ((h >> 6) & 3) : 2;

  if (objects && type == 1) { // Source_Capabilities
    // A source response also confirms receipt of Get_Source_Cap if its GoodCRC
    // was lost by the sink.
    if (awaitingTxGoodCrc) {
      awaitingTxGoodCrc = false;
      nextTxId = (nextTxId + 1) & 7;
    }
    selectedPosition = 0;
    selectedVoltage = selectedCurrent = 0;
    for (uint8_t i = 0; i < objects; ++i) {
      const uint32_t pdo = read32(&message[2 + 4 * i]);
      if ((pdo >> 30) != 0) continue; // Fixed PDOs only.
      const uint16_t millivolts = ((pdo >> 10) & 0x3ff) * 50;
      const uint16_t milliamps = (pdo & 0x3ff) * 10;
      if (millivolts == 20000 && milliamps >= 3000) {
        selectedPosition = i + 1;
        selectedVoltage = 20000;
        selectedCurrent = 3000;
        break;
      }
      if (i == 0 && millivolts == 5000 && milliamps >= 500) {
        selectedPosition = 1;
        selectedVoltage = 5000;
        selectedCurrent = 500;
      }
    }
    contractVoltage = contractCurrent = 0;
    state = State::attached;
    stateSince = millis();
    return;
  }
  if (objects == 0 && type == 13) { // Soft_Reset
    nextTxId = 0;
    awaitingTxGoodCrc = false;
    lastRxId = 0xff;
    selectedPosition = 0;
    contractVoltage = contractCurrent = 0;
    state = State::attached;
    stateSince = millis();
    softResetAcceptPending = true; // Send Accept after GoodCRC completes.
    return;
  }
  if (objects == 0 && type == 3 && state == State::waitAccept) {
    state = State::waitPsRdy;
    stateSince = millis();
  } else if (objects == 0 && type == 6 && state == State::waitPsRdy) {
    contractVoltage = selectedVoltage;
    contractCurrent = selectedCurrent;
    state = State::ready;
  } else if (objects == 0 && (type == 4 || type == 12) && state == State::waitAccept) {
    // Reject/Wait: leave the source at its current safe voltage.
    selectedPosition = 0;
    state = State::attached;
    stateSince = millis();
  }
}
} // namespace

extern "C" void UCPD1_IRQHandler(void) {
  const uint32_t sr = UCPD1->SR;
  if (sr & UCPD_SR_RXORDDET) {
    rxScratchLength = 0;
    UCPD1->ICR = UCPD_ICR_RXORDDETCF;
  }
  if (sr & UCPD_SR_RXNE) {
    const uint8_t byte = uint8_t(LL_UCPD_ReadData(UCPD1));
    if (rxScratchLength < sizeof(rxScratch)) rxScratch[rxScratchLength++] = byte;
  }
  if (sr & UCPD_SR_RXOVR) {
    rxScratchLength = 0;
    UCPD1->ICR = UCPD_ICR_RXOVRCF;
  }
  if (sr & UCPD_SR_RXHRSTDET) {
    hardReset = true;
    UCPD1->ICR = UCPD_ICR_RXHRSTDETCF;
  }
  if (sr & (UCPD_SR_TXMSGSENT | UCPD_SR_TXMSGDISC |
            UCPD_SR_TXMSGABT | UCPD_SR_TXUND)) {
    if (!(sr & UCPD_SR_TXMSGSENT)) txFailed = true;
    txBusy = false;
    UCPD1->ICR = UCPD_ICR_TXMSGSENTCF | UCPD_ICR_TXMSGDISCCF |
                 UCPD_ICR_TXMSGABTCF | UCPD_ICR_TXUNDCF;
  }
  if (sr & UCPD_SR_RXMSGEND) {
    const bool valid = !(sr & (UCPD_SR_RXERR | UCPD_SR_RXOVR)) &&
                       rxScratchLength >= 2 &&
                       LL_UCPD_ReadRxOrderSet(UCPD1) == LL_UCPD_RXORDSET_SOP;
    if (valid) {
      const uint16_t h = uint16_t(rxScratch[0]) | (uint16_t(rxScratch[1]) << 8);
      const bool isGoodCrc = ((h >> 12) & 7) == 0 && (h & 31) == 1;
      if (isGoodCrc && awaitingTxGoodCrc && ((h >> 9) & 7) == nextTxId) {
        awaitingTxGoodCrc = false;
        nextTxId = (nextTxId + 1) & 7;
      }
      const uint8_t nextHead = (rxHead + 1) & 3;
      if (!isGoodCrc && nextHead != rxTail) {
        rxQueueLength[rxHead] = rxScratchLength;
        for (uint8_t i = 0; i < rxScratchLength; ++i) rxQueue[rxHead][i] = rxScratch[i];
        rxHead = nextHead;
      }
      UCPD1->ICR = UCPD_ICR_RXMSGENDCF;
      if (!isGoodCrc) {
        const uint16_t crc = header(1, 0, (h >> 9) & 7, (h >> 6) & 3);
        startTx(crc, 0, 0);
      }
    }
    rxScratchLength = 0;
    UCPD1->ICR = UCPD_ICR_RXMSGENDCF;
  }
  if ((sr & UCPD_SR_TXIS) && txBusy) {
    if (txIndex < txLength) LL_UCPD_WriteData(UCPD1, txMessage[txIndex++]);
    if (txIndex == txLength) UCPD1->IMR &= ~UCPD_IMR_TXISIE;
  }
  if (sr & UCPD_SR_TYPECEVT1) UCPD1->ICR = UCPD_ICR_TYPECEVT1CF;
  if (sr & UCPD_SR_TYPECEVT2) UCPD1->ICR = UCPD_ICR_TYPECEVT2CF;
}

bool beginUsbPdSink() {
  pinMode(PD2, OUTPUT); // TCPP03 EN / PD_EN.
  digitalWrite(PD2, HIGH);
  delay(1);
  Wire.beginTransmission(TCPP_ADDRESS);
  Wire.write(TCPP_REG0);
  Wire.write(TCPP_NORMAL_GDC_ON);
  if (Wire.endTransmission() != 0) return false;

  // HSI16 is the G4 UCPD kernel clock. Keep it running if the application
  // selected another system clock. 16 MHz / 2 / 14 = 571 kHz half-bit clock.
  RCC->CR |= RCC_CR_HSION;
  const uint32_t clockStart = millis();
  while (!(RCC->CR & RCC_CR_HSIRDY)) {
    if (millis() - clockStart > 10) return false;
  }
  RCC->APB1ENR2 |= RCC_APB1ENR2_UCPD1EN;
  RCC->AHB2ENR |= RCC_AHB2ENR_GPIOBEN;
  // CC1=PB6 and CC2=PB4 use analog mode, no GPIO pull resistors.
  GPIOB->MODER |= (3u << (4 * 2)) | (3u << (6 * 2));
  GPIOB->PUPDR &= ~((3u << (4 * 2)) | (3u << (6 * 2)));
  LL_UCPD_Disable(UCPD1);
  UCPD1->CFG1 = LL_UCPD_PSC_DIV2 | (7u << UCPD_CFG1_TRANSWIN_Pos) |
                (16u << UCPD_CFG1_IFRGAP_Pos) | 13u;
  LL_UCPD_SetRxOrderSet(UCPD1, LL_UCPD_ORDERSET_SOP | LL_UCPD_ORDERSET_HARDRST);
  LL_UCPD_SetRxMode(UCPD1, LL_UCPD_RXMODE_NORMAL);
  LL_UCPD_Enable(UCPD1);
  detect();
  NVIC_SetPriority(UCPD1_IRQn, 0);
  NVIC_EnableIRQ(UCPD1_IRQn);
  PWR->CR3 |= PWR_CR3_UCPD_DBDIS; // Release dead-battery Rd after UCPD owns CC.
  initialized = true;
  return true;
}

void serviceUsbPdSink() {
  if (!initialized) return;
  if (hardReset) {
    hardReset = false;
    NVIC_DisableIRQ(UCPD1_IRQn);
    detect();
    NVIC_EnableIRQ(UCPD1_IRQn);
  }
  if (activeCc && ccOpen()) {
    NVIC_DisableIRQ(UCPD1_IRQn);
    detect();
    NVIC_EnableIRQ(UCPD1_IRQn);
    return;
  }
  if (state == State::detached) {
    const uint8_t cc = LL_UCPD_GetTypeCVstateCC1(UCPD1) != LL_UCPD_SNK_CC1_VOPEN ? 1 :
                       LL_UCPD_GetTypeCVstateCC2(UCPD1) != LL_UCPD_SNK_CC2_VOPEN ? 2 : 0;
    if (!cc) attachSince = 0;
    else if (!attachSince) attachSince = millis();
    else if (millis() - attachSince >= ATTACH_DEBOUNCE_MS) attach(cc);
    return;
  }
  while (rxTail != rxHead) {
    uint8_t copy[32];
    NVIC_DisableIRQ(UCPD1_IRQn);
    const uint8_t length = rxQueueLength[rxTail];
    for (uint8_t i = 0; i < length; ++i) copy[i] = rxQueue[rxTail][i];
    rxTail = (rxTail + 1) & 3;
    NVIC_EnableIRQ(UCPD1_IRQn);
    processMessage(copy, length);
  }
  if (softResetAcceptPending && !txBusy) {
    if (send(3)) softResetAcceptPending = false;
    return;
  }
  if (state == State::attached && selectedPosition && !txBusy) requestSelected();
  if (state == State::attached && !selectedPosition && !txBusy &&
      millis() - lastGetCaps >= 500) {
    if (send(7)) lastGetCaps = millis(); // Get_Source_Cap
  }
  if ((state == State::waitAccept || state == State::waitPsRdy) &&
      millis() - stateSince >= RESPONSE_TIMEOUT_MS) {
    if (requestRetries++ < 2 && state == State::waitAccept) {
      state = State::attached;
    } else {
      selectedPosition = 0;
      contractVoltage = contractCurrent = 0;
      state = State::attached;
    }
  }
}

bool usbPd20V3AReady() { return state == State::ready && contractVoltage == 20000 && contractCurrent == 3000; }
uint16_t usbPdContractMillivolts() { return contractVoltage; }
uint16_t usbPdContractMilliamps() { return contractCurrent; }
