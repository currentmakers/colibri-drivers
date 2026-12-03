#include <string.h>
#include "colibri-sdk/colibri-io.h"
#include "colibri-sdk/colibri.h"
#include "colibri-sdk/colibri-io-eeprom.h"
#include "pic-code-io_aic-gen.h"

#define TEXT_AREA_START (0x200)
#define VENDOR "CurrentMakers\0"
#define MODEL "Colibri AIC\0"
#define MODEL_URL "https://currentmakers.com/products/colibri/colibri-aic\0"
#define DOC_URL "https://currentmakers.com/docs/colibri/colibri-aic\0"

void eeprom_layout(eeprom_layout_t* layout)
{
    layout->fingerprint = 0xdeadface;
    layout->vendor_id = 1;
    layout->vendor_model_id = 0x0001;
    layout->vendor_revision = 0x41; // 'A'

    layout->vendor_name_ptr = TEXT_AREA_START;
    layout->vendor_name_len = sizeof(VENDOR);
    layout->vendor_model_ptr = TEXT_AREA_START + sizeof(VENDOR);
    layout->vendor_model_len = sizeof(MODEL);

    layout->product_link_ptr = TEXT_AREA_START + sizeof(VENDOR) + sizeof(MODEL);
    layout->product_link_len = sizeof(MODEL_URL);
    layout->doc_link_ptr = TEXT_AREA_START + sizeof(VENDOR) + sizeof(MODEL) + sizeof(MODEL_URL);
    layout->doc_link_len = sizeof(DOC_URL);

    unsigned maxsize = sizeof(layout->text_area);
    char* texts = VENDOR MODEL MODEL_URL DOC_URL;
    unsigned text_size = TEXT_AREA_START + sizeof(VENDOR) + sizeof(MODEL) + sizeof(MODEL_URL) + sizeof(DOC_URL);
    __builtin_memcpy(layout->text_area,
           texts,
           text_size
    );
    __builtin_memcpy(layout->pic_arm, io_aic, io_aic_len);
    layout->code_pic_len = io_aic_len;
}
