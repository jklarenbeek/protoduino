/* Internal to fields.h. One stack byte per container. Only the first
 * scalar matching the requested object key is retained. */
enum { FJ_VALUE, FJ_OBJECT, FJ_ARRAY, FJ_KEY, FJ_COLON, FJ_AFTER, FJ_DONE };
enum { FJ_STRING = 1, FJ_NAME, FJ_NUMBER, FJ_TRUE, FJ_FALSE, FJ_NULL };
enum { FJ_MINUS, FJ_ZERO, FJ_INTEGER, FJ_DOT, FJ_DECIMAL, FJ_EXP, FJ_SIGN, FJ_POWER };

static inline void field_json_end(field_reader_t *r)
{
  field_end_value(r);
  r->state = r->depth ? FJ_AFTER : FJ_DONE;
  r->token = 0;
}

static inline void field_json_string(field_reader_t *r, uint8_t c)
{
  bool key = r->token == FJ_NAME;
  if (r->digits) {
    uint8_t digit = field_hex(c);
    if (digit > 15) { r->result = FIELD_INVALID; return; }
    r->code = (r->code << 4) | digit;
    if (--r->digits) return;
    uint32_t cp = r->code;
    if (r->high) {
      if (cp < 0xdc00 || cp > 0xdfff) { r->result = FIELD_INVALID; return; }
      cp = 0x10000UL + ((uint32_t)(r->high - 0xd800U) << 10) + cp - 0xdc00;
      r->high = 0;
    } else if (cp >= 0xd800 && cp <= 0xdbff) {
      r->high = (uint16_t)cp;
      return;
    } else if (cp >= 0xdc00 && cp <= 0xdfff) { r->result = FIELD_INVALID; return; }
    char encoded[4];
    uint8_t bytes = utf8_fromrune32(encoded, cp);
    for (uint8_t i = 0; i < bytes; ++i) field_emit(r, (uint8_t)encoded[i], key);
    return;
  }
  if (r->escape) {
    r->escape = false;
    if (c == 'u') { r->digits = 4; r->code = 0; return; }
    if (r->high) { r->result = FIELD_INVALID; return; }
    switch (c) {
      case '"': case '\\': case '/': break;
      case 'b': c = '\b'; break;
      case 'f': c = '\f'; break;
      case 'n': c = '\n'; break;
      case 'r': c = '\r'; break;
      case 't': c = '\t'; break;
      default: r->result = FIELD_INVALID; return;
    }
  } else if (c == '\\') { r->escape = true; return; }
  else if (c < 32 || r->high) { r->result = FIELD_INVALID; return; }
  else if (c == '"') {
    if (key) { field_select(r); r->state = FJ_COLON; r->token = 0; }
    else field_json_end(r);
    return;
  }
  field_emit(r, c, key);
}

/* Return false only for a delimiter following a complete number. */
static inline bool field_json_number(field_reader_t *r, uint8_t c)
{
  uint8_t n = r->number;
  if (c >= '0' && c <= '9' && n != FJ_ZERO) {
    if (n == FJ_MINUS) r->number = c == '0' ? FJ_ZERO : FJ_INTEGER;
    if (n == FJ_DOT) r->number = FJ_DECIMAL;
    if (n == FJ_EXP || n == FJ_SIGN) r->number = FJ_POWER;
  } else if (c == '.' && (n == FJ_INTEGER || n == FJ_ZERO)) r->number = FJ_DOT;
  else if ((c == 'e' || c == 'E') && (n == FJ_ZERO || n == FJ_INTEGER || n == FJ_DECIMAL))
    r->number = FJ_EXP;
  else if ((c == '+' || c == '-') && n == FJ_EXP) r->number = FJ_SIGN;
  else if (n == FJ_INTEGER || n == FJ_ZERO || n == FJ_DECIMAL || n == FJ_POWER) {
    field_json_end(r);
    return false;
  } else { r->result = FIELD_INVALID; return true; }
  field_emit(r, c, false);
  return true;
}

static inline void field_json_byte(field_reader_t *r, uint8_t c)
{
  if (r->token == FJ_NAME || r->token == FJ_STRING) { field_json_string(r, c); return; }
  if (r->token >= FJ_TRUE) {
    const char *literal = r->token == FJ_TRUE ? "true" : r->token == FJ_FALSE ? "false" : "null";
    if ((uint8_t)literal[r->number++] != c) { r->result = FIELD_INVALID; return; }
    field_emit(r, c, false);
    if (!literal[r->number]) field_json_end(r);
    return;
  }
  if (r->token == FJ_NUMBER && field_json_number(r, c)) return;
  if (c == ' ' || c == '\t' || c == '\r' || c == '\n') return;
  if (c == '}' || c == ']') {
    if (!r->depth || r->stack[r->depth - 1] != c ||
        (r->state != FJ_OBJECT && r->state != FJ_ARRAY && r->state != FJ_AFTER)) {
      r->result = FIELD_INVALID;
      return;
    }
    --r->depth;
    field_json_end(r);
    return;
  }
  if (r->state == FJ_AFTER) {
    if (c != ',') r->result = FIELD_INVALID;
    else r->state = r->stack[r->depth - 1] == '}' ? FJ_KEY : FJ_VALUE;
    return;
  }
  if (r->state == FJ_OBJECT || r->state == FJ_KEY) {
    if (c == '"') r->token = FJ_NAME;
    else r->result = FIELD_INVALID;
    return;
  }
  if (r->state == FJ_COLON) {
    if (c == ':') r->state = FJ_VALUE;
    else r->result = FIELD_INVALID;
    return;
  }
  if (r->state == FJ_DONE) { r->result = FIELD_INVALID; return; }
  if (c == '{' || c == '[') {
    if (r->depth == FIELD_CONF_DEPTH) { r->result = FIELD_LIMIT; return; }
    r->stack[r->depth++] = c == '{' ? '}' : ']';
    r->state = c == '{' ? FJ_OBJECT : FJ_ARRAY;
    r->selected = false;
  } else if (c == '"') r->token = FJ_STRING;
  else {
    if (c == '-' || (c >= '0' && c <= '9')) {
      r->token = FJ_NUMBER;
      r->number = c == '-' ? FJ_MINUS : c == '0' ? FJ_ZERO : FJ_INTEGER;
    } else if (c == 't' || c == 'f' || c == 'n') {
      r->token = c == 't' ? FJ_TRUE : c == 'f' ? FJ_FALSE : FJ_NULL;
      r->number = 1;
    } else { r->result = FIELD_INVALID; return; }
    field_emit(r, c, false);
  }
}
