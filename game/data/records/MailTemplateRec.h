#pragma once

#include <cstdint>
#include "engine/formats/tables/StockRows.h"

class MailTemplateRec {
    public:
    int32_t m_id;
    const char* m_subject;
    const char* m_body;

    static constexpr Formats::TableFiles FILES = { .stock = "MailTemplate" };

    static consteval auto StockColumns() {
        return Formats::StockList(
            Formats::Id(&MailTemplateRec::m_id),
            Formats::Localised(&MailTemplateRec::m_subject),
            Formats::Localised(&MailTemplateRec::m_body));
    }
};
