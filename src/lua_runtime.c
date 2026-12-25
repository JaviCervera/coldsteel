/*
 * lua_runtime.c - private SteelBasic runtime helpers for the Lua backend.
 *
 * These helpers preserve the previous SteelBasic numeric semantics:
 * 32-bit wrapping integer arithmetic and bitwise operations, IEEE-754
 * single-precision float operations, and the SteelBasic conversion/formatting
 * rules. Objects, arrays and Data are implemented in the private Lua prelude
 * below using plain Lua tables and closures.
 */

#include "lua_runtime.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lauxlib.h"

static int g_failed;
static const char *g_failure;

void lua_runtime_reset_failure(void)
{
    g_failed = 0;
    g_failure = 0;
}

int lua_runtime_failed(void)
{
    return g_failed;
}

const char *lua_runtime_failure(void)
{
    return g_failure != 0 ? g_failure : "language";
}

static void fail(const char *why)
{
    if (!g_failed) {
        g_failed = 1;
        g_failure = why;
    }
}

static int32_t number_arg(lua_State *L, int index)
{
    return (int32_t)lua_tonumber(L, index);
}

static float float_arg(lua_State *L, int index)
{
    return (float)lua_tonumber(L, index);
}

static int push_int(lua_State *L, int32_t value)
{
    lua_pushnumber(L, (lua_Number)value);
    return 1;
}

static int push_float(lua_State *L, float value)
{
    lua_pushnumber(L, (lua_Number)value);
    return 1;
}

/* ---- integer arithmetic ------------------------------------------------ */

static int sb_iadd(lua_State *L)
{
    uint32_t a = (uint32_t)number_arg(L, 1);
    uint32_t b = (uint32_t)number_arg(L, 2);
    return push_int(L, (int32_t)(a + b));
}

static int sb_isub(lua_State *L)
{
    uint32_t a = (uint32_t)number_arg(L, 1);
    uint32_t b = (uint32_t)number_arg(L, 2);
    return push_int(L, (int32_t)(a - b));
}

static int sb_imul(lua_State *L)
{
    uint32_t a = (uint32_t)number_arg(L, 1);
    uint32_t b = (uint32_t)number_arg(L, 2);
    return push_int(L, (int32_t)(a * b));
}

static int32_t floored_div(int32_t value, int32_t divisor)
{
    /* Floored division with a matching remainder, matching SteelBasic's
       historical 32-bit integer semantics. */
    uint32_t a = value < 0 ? 0u - (uint32_t)value : (uint32_t)value;
    uint32_t b = divisor < 0 ? 0u - (uint32_t)divisor : (uint32_t)divisor;
    uint32_t q = a / b;
    int32_t quotient = (int32_t)(((value < 0) != (divisor < 0)) ? 0u - q : q);
    uint32_t remainder = (uint32_t)value - (uint32_t)quotient * (uint32_t)divisor;
    if (remainder != 0 && (int32_t)((uint32_t)remainder ^ (uint32_t)divisor) < 0)
        quotient--;
    return quotient;
}

static int sb_idiv(lua_State *L)
{
    int32_t a = number_arg(L, 1);
    int32_t b = number_arg(L, 2);
    if (b == 0)
        return luaL_error(L, "division by zero");
    if (b == -1)
        return push_int(L, (int32_t)(0u - (uint32_t)a));
    return push_int(L, floored_div(a, b));
}

static int sb_imod(lua_State *L)
{
    int32_t a = number_arg(L, 1);
    int32_t b = number_arg(L, 2);
    int32_t q;
    if (b == 0)
        return luaL_error(L, "division by zero");
    if (b == -1)
        return push_int(L, 0);
    q = floored_div(a, b);
    return push_int(L, (int32_t)((uint32_t)a - (uint32_t)q * (uint32_t)b));
}

static int sb_ineg(lua_State *L)
{
    uint32_t a = (uint32_t)number_arg(L, 1);
    return push_int(L, (int32_t)(0u - a));
}

static int sb_inot(lua_State *L)
{
    return push_int(L, (int32_t)~(uint32_t)number_arg(L, 1));
}

static int sb_iand(lua_State *L)
{
    return push_int(L, (int32_t)((uint32_t)number_arg(L, 1) &
                                  (uint32_t)number_arg(L, 2)));
}

static int sb_ior(lua_State *L)
{
    return push_int(L, (int32_t)((uint32_t)number_arg(L, 1) |
                                  (uint32_t)number_arg(L, 2)));
}

static int sb_ixor(lua_State *L)
{
    return push_int(L, (int32_t)((uint32_t)number_arg(L, 1) ^
                                  (uint32_t)number_arg(L, 2)));
}

static int sb_ishl(lua_State *L)
{
    uint32_t a = (uint32_t)number_arg(L, 1);
    uint32_t b = (uint32_t)number_arg(L, 2) & 31u;
    return push_int(L, (int32_t)(a << b));
}

static int sb_ishr(lua_State *L)
{
    uint32_t a = (uint32_t)number_arg(L, 1);
    uint32_t b = (uint32_t)number_arg(L, 2) & 31u;
    return push_int(L, (int32_t)(a >> b));
}

static int sb_isar(lua_State *L)
{
    int32_t a = number_arg(L, 1);
    uint32_t b = (uint32_t)number_arg(L, 2) & 31u;
    if (b == 0)
        return push_int(L, a);
    return push_int(L, (int32_t)(a < 0 ? ~(~(uint32_t)a >> b) : ((uint32_t)a >> b)));
}

static int sb_iabs(lua_State *L)
{
    uint32_t a = (uint32_t)number_arg(L, 1);
    if ((int32_t)a < 0)
        return push_int(L, (int32_t)(0u - a));
    return push_int(L, (int32_t)a);
}

static int sb_isgn(lua_State *L)
{
    int32_t a = number_arg(L, 1);
    return push_int(L, a > 0 ? 1 : (a < 0 ? -1 : 0));
}

/* ---- float arithmetic -------------------------------------------------- */

static int sb_fadd(lua_State *L)
{
    float a = float_arg(L, 1);
    float b = float_arg(L, 2);
    return push_float(L, (float)((double)a + (double)b));
}

static int sb_fsub(lua_State *L)
{
    float a = float_arg(L, 1);
    float b = float_arg(L, 2);
    return push_float(L, (float)((double)a - (double)b));
}

static int sb_fmul(lua_State *L)
{
    float a = float_arg(L, 1);
    float b = float_arg(L, 2);
    return push_float(L, (float)((double)a * (double)b));
}

static int sb_fdiv(lua_State *L)
{
    float a = float_arg(L, 1);
    float b = float_arg(L, 2);
    return push_float(L, (float)((double)a / (double)b));
}

static int sb_fmod(lua_State *L)
{
    float a = float_arg(L, 1);
    float b = float_arg(L, 2);
    if (b == 0.0f)
        return push_float(L, 0.0f);
    return push_float(L, (float)fmod((double)a, (double)b));
}

static int sb_fpow(lua_State *L)
{
    float a = float_arg(L, 1);
    float b = float_arg(L, 2);
    return push_float(L, (float)pow((double)a, (double)b));
}

static int sb_fabs(lua_State *L)
{
    float a = float_arg(L, 1);
    return push_float(L, a < 0.0f ? -a : a);
}

static int sb_fsgn(lua_State *L)
{
    float a = float_arg(L, 1);
    return push_float(L, a > 0.0f ? 1.0f : (a < 0.0f ? -1.0f : 0.0f));
}

static int sb_fcmp(lua_State *L)
{
    float a = float_arg(L, 1);
    float b = float_arg(L, 2);
    if (a == b)
        return push_int(L, 0);
    if (a > b)
        return push_int(L, 1);
    return push_int(L, -1);
}

static int sb_math_exp(lua_State *L)
{
    float value = float_arg(L, 1);
    float result = (float)exp((double)value);
    if (result > 3.4028234e38f || result != result) {
        fail("math");
        return push_float(L, 0.0f);
    }
    return push_float(L, result);
}

static int sb_math_log(lua_State *L)
{
    float value = float_arg(L, 1);
    if (!(value > 0.0f)) {
        fail("math");
        return push_float(L, 0.0f);
    }
    return push_float(L, (float)log((double)value));
}

static int sb_math_log10(lua_State *L)
{
    float value = float_arg(L, 1);
    if (!(value > 0.0f)) {
        fail("math");
        return push_float(L, 0.0f);
    }
    return push_float(L, (float)log10((double)value));
}

static int32_t float_to_int_even(float value)
{
    int32_t whole;
    float fraction;

    if (!(value == value))
        return 0;
    if (value >= 2147483648.0f)
        return 2147483647;
    if (value <= -2147483648.0f)
        return (int32_t)(-2147483647 - 1);
    whole = (int32_t)value;
    fraction = value - (float)whole;
    if (fraction >= 0.0f) {
        if (fraction > 0.5f)
            return whole + 1;
        if (fraction < 0.5f)
            return whole;
        return (whole & 1) ? whole + 1 : whole;
    }
    if (fraction < -0.5f)
        return whole - 1;
    if (fraction > -0.5f)
        return whole;
    return (whole & 1) ? whole - 1 : whole;
}

static int sb_ftoi(lua_State *L)
{
    return push_int(L, float_to_int_even(float_arg(L, 1)));
}

static int sb_itof(lua_State *L)
{
    return push_float(L, (float)number_arg(L, 1));
}

static int sb_ffrombits(lua_State *L)
{
    union {
        uint32_t u;
        float f;
    } convert;
    convert.u = (uint32_t)number_arg(L, 1);
    return push_float(L, convert.f);
}

static int sb_stoi(lua_State *L)
{
    const char *text = lua_tostring(L, 1);
    uint32_t value = 0;
    int negative = 0;
    int i = 0;
    if (text == 0)
        text = "";
    while (text[i] == ' ' || text[i] == '\t')
        i++;
    if (text[i] == '-' || text[i] == '+') {
        negative = text[i] == '-';
        i++;
    }
    while (text[i] >= '0' && text[i] <= '9') {
        value = value * 10u + (uint32_t)(text[i] - '0');
        i++;
    }
    return push_int(L, negative ? (int32_t)(0u - value) : (int32_t)value);
}

static int sb_stof(lua_State *L)
{
    const char *text = lua_tostring(L, 1);
    return push_float(L, (float)strtod(text != 0 ? text : "", 0));
}

static int sb_itoa(lua_State *L)
{
    char buffer[32];
    sprintf(buffer, "%d", (int)number_arg(L, 1));
    lua_pushstring(L, buffer);
    return 1;
}

static int sb_ffmt6(lua_State *L)
{
    char buffer[64];
    sprintf(buffer, "%.6g", (double)float_arg(L, 1));
    lua_pushstring(L, buffer);
    return 1;
}

static int sb_weak_table(lua_State *L)
{
    lua_newtable(L);
    lua_newtable(L);
    lua_pushliteral(L, "v");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    return 1;
}

static int sb_fail(lua_State *L)
{
    (void)L;
    fail("language");
    return 0;
}

static int sb_strcmp(lua_State *L)
{
    const char *a = lua_tostring(L, 1);
    const char *b = lua_tostring(L, 2);
    int result = strcmp(a != 0 ? a : "", b != 0 ? b : "");
    return push_int(L, result < 0 ? -1 : (result > 0 ? 1 : 0));
}

static const luaL_Reg sb_runtime_functions[] = {
    {"__sb_iadd", sb_iadd},
    {"__sb_isub", sb_isub},
    {"__sb_imul", sb_imul},
    {"__sb_idiv", sb_idiv},
    {"__sb_imod", sb_imod},
    {"__sb_ineg", sb_ineg},
    {"__sb_inot", sb_inot},
    {"__sb_iand", sb_iand},
    {"__sb_ior", sb_ior},
    {"__sb_ixor", sb_ixor},
    {"__sb_ishl", sb_ishl},
    {"__sb_ishr", sb_ishr},
    {"__sb_isar", sb_isar},
    {"__sb_iabs", sb_iabs},
    {"__sb_isgn", sb_isgn},
    {"__sb_fadd", sb_fadd},
    {"__sb_fsub", sb_fsub},
    {"__sb_fmul", sb_fmul},
    {"__sb_fdiv", sb_fdiv},
    {"__sb_fmod", sb_fmod},
    {"__sb_fpow", sb_fpow},
    {"__sb_fabs", sb_fabs},
    {"__sb_fsgn", sb_fsgn},
    {"__sb_fcmp", sb_fcmp},
    {"__sb_math_exp", sb_math_exp},
    {"__sb_math_log", sb_math_log},
    {"__sb_math_log10", sb_math_log10},
    {"__sb_ftoi", sb_ftoi},
    {"__sb_itof", sb_itof},
    {"__sb_ffrombits", sb_ffrombits},
    {"__sb_stoi", sb_stoi},
    {"__sb_stof", sb_stof},
    {"__sb_itoa", sb_itoa},
    {"__sb_ffmt6", sb_ffmt6},
    {"__sb_weak_table", sb_weak_table},
    {"__sb_fail", sb_fail},
    {"__sb_strcmp", sb_strcmp},
    {0, 0}
};

static const char sb_runtime_prelude[] =
"local K_TYPE = {}\n"
"local K_PREV = {}\n"
"local K_NEXT = {}\n"
"local K_HANDLE = {}\n"
"local K_INLIST = {}\n"
"local K_KIND = {}\n"
"local K_DIMS = {}\n"
"local K_SIZES = {}\n"
"local K_DATA = {}\n"
"local types = {}\n"
"local heads = {}\n"
"local tails = {}\n"
"local handles = __sb_weak_table()\n"
"local next_handle = 0\n"
"local function def(kind)\n"
"  if kind == 0 then return 0\n"
"  elseif kind == 1 then return 0.0\n"
"  elseif kind == 2 then return \"\"\n"
"  else return nil end\n"
"end\n"
"function __sb_define_type(id, fields)\n"
"  types[id] = fields\n"
"end\n"
"function __sb_field_get(obj, offset, default)\n"
"  if obj == nil then return default end\n"
"  local v = obj[offset]\n"
"  if v == nil then return default end\n"
"  return v\n"
"end\n"
"function __sb_field_set(obj, offset, value)\n"
"  if obj == nil then return nil end\n"
"  obj[offset] = value\n"
"  return nil\n"
"end\n"
"function __sb_field_vec_get(obj, offset, index, default)\n"
"  if obj == nil then return default end\n"
"  local a = obj[offset]\n"
"  if a == nil then return default end\n"
"  return __sb_aget(a, index)\n"
"end\n"
"function __sb_field_vec_set(obj, offset, index, value)\n"
"  if obj == nil then return nil end\n"
"  local a = obj[offset]\n"
"  if a == nil then return nil end\n"
"  __sb_aset(a, value, index)\n"
"  return nil\n"
"end\n"
"function __sb_new(id)\n"
"  local obj = {}\n"
"  local fields = types[id]\n"
"  if fields ~= nil then\n"
"    local i = 1\n"
"    while fields[i] ~= nil do\n"
"      local f = fields[i]\n"
"      local offset = f[1]\n"
"      local kind = f[2]\n"
"      local size = f[3]\n"
"      if size ~= nil and size > 1 then\n"
"        obj[offset] = __sb_dim(kind, 1, size)\n"
"      else\n"
"        obj[offset] = def(kind)\n"
"      end\n"
"      i = i + 1\n"
"    end\n"
"  end\n"
"  obj[K_TYPE] = id\n"
"  obj[K_INLIST] = true\n"
"  obj[K_PREV] = tails[id]\n"
"  if tails[id] ~= nil then tails[id][K_NEXT] = obj else heads[id] = obj end\n"
"  tails[id] = obj\n"
"  next_handle = next_handle + 1\n"
"  local h = next_handle\n"
"  obj[K_HANDLE] = h\n"
"  handles[h] = obj\n"
"  return obj\n"
"end\n"
"function __sb_delete(obj)\n"
"  if obj == nil then return nil end\n"
"  if obj[K_INLIST] then\n"
"    local id = obj[K_TYPE]\n"
"    local prev = obj[K_PREV]\n"
"    local next = obj[K_NEXT]\n"
"    if prev ~= nil then prev[K_NEXT] = next else heads[id] = next end\n"
"    if next ~= nil then next[K_PREV] = prev else tails[id] = prev end\n"
"    obj[K_PREV] = nil\n"
"    obj[K_NEXT] = nil\n"
"    obj[K_INLIST] = nil\n"
"  end\n"
"  return nil\n"
"end\n"
"function __sb_delete_each(id)\n"
"  local obj = heads[id]\n"
"  while obj ~= nil do\n"
"    local next = obj[K_NEXT]\n"
"    __sb_delete(obj)\n"
"    obj = next\n"
"  end\n"
"  heads[id] = nil\n"
"  tails[id] = nil\n"
"  return nil\n"
"end\n"
"function __sb_first(id)\n"
"  return heads[id]\n"
"end\n"
"function __sb_last(id)\n"
"  return tails[id]\n"
"end\n"
"function __sb_after(obj)\n"
"  if obj == nil then return nil end\n"
"  return obj[K_NEXT]\n"
"end\n"
"function __sb_before(obj)\n"
"  if obj == nil then return nil end\n"
"  return obj[K_PREV]\n"
"end\n"
"function __sb_handle(obj)\n"
"  if obj == nil then return 0 end\n"
"  local h = obj[K_HANDLE]\n"
"  if h == nil then return 0 end\n"
"  return h\n"
"end\n"
"function __sb_cast(id, h)\n"
"  if h == nil or h == 0 then return nil end\n"
"  local obj = handles[h]\n"
"  if obj ~= nil and obj[K_TYPE] == id then return obj end\n"
"  return nil\n"
"end\n"
"function __sb_insert(obj, ref, after)\n"
"  if obj == nil or ref == nil then return nil end\n"
"  if obj[K_INLIST] then\n"
"    local oid = obj[K_TYPE]\n"
"    local prev = obj[K_PREV]\n"
"    local next = obj[K_NEXT]\n"
"    if prev ~= nil then prev[K_NEXT] = next else heads[oid] = next end\n"
"    if next ~= nil then next[K_PREV] = prev else tails[oid] = prev end\n"
"    obj[K_INLIST] = nil\n"
"  end\n"
"  local id = ref[K_TYPE]\n"
"  obj[K_TYPE] = id\n"
"  obj[K_INLIST] = true\n"
"  if after ~= 0 then\n"
"    local next = ref[K_NEXT]\n"
"    obj[K_PREV] = ref\n"
"    obj[K_NEXT] = next\n"
"    if next ~= nil then next[K_PREV] = obj else tails[id] = obj end\n"
"    ref[K_NEXT] = obj\n"
"  else\n"
"    local prev = ref[K_PREV]\n"
"    obj[K_NEXT] = ref\n"
"    obj[K_PREV] = prev\n"
"    if prev ~= nil then prev[K_NEXT] = obj else heads[id] = obj end\n"
"    ref[K_PREV] = obj\n"
"  end\n"
"  return nil\n"
"end\n"
"function __sb_dim(kind, dims, s1, s2, s3, s4, s5, s6, s7, s8)\n"
"  local sizes = {s1, s2, s3, s4, s5, s6, s7, s8}\n"
"  local a = {}\n"
"  a[K_KIND] = kind\n"
"  a[K_DIMS] = dims\n"
"  a[K_SIZES] = sizes\n"
"  a[K_DATA] = {}\n"
"  local count = 1\n"
"  local i = 1\n"
"  while i <= dims do\n"
"    local s = sizes[i]\n"
"    if s == nil or s <= 0 then __sb_fail(); return a end\n"
"    count = count * s\n"
"    if count > 262144 then __sb_fail(); return a end\n"
"    i = i + 1\n"
"  end\n"
"  return a\n"
"end\n"
"local function flat(a, i1, i2, i3, i4, i5, i6, i7, i8)\n"
"  local d = a[K_DIMS]\n"
"  local s = a[K_SIZES]\n"
"  local idx = 0\n"
"  local v = i1\n"
"  if v == nil or v < 0 or v >= s[1] then return -1 end\n"
"  idx = v\n"
"  if d >= 2 then v = i2; if v == nil or v < 0 or v >= s[2] then return -1 end; idx = idx * s[2] + v end\n"
"  if d >= 3 then v = i3; if v == nil or v < 0 or v >= s[3] then return -1 end; idx = idx * s[3] + v end\n"
"  if d >= 4 then v = i4; if v == nil or v < 0 or v >= s[4] then return -1 end; idx = idx * s[4] + v end\n"
"  if d >= 5 then v = i5; if v == nil or v < 0 or v >= s[5] then return -1 end; idx = idx * s[5] + v end\n"
"  if d >= 6 then v = i6; if v == nil or v < 0 or v >= s[6] then return -1 end; idx = idx * s[6] + v end\n"
"  if d >= 7 then v = i7; if v == nil or v < 0 or v >= s[7] then return -1 end; idx = idx * s[7] + v end\n"
"  if d >= 8 then v = i8; if v == nil or v < 0 or v >= s[8] then return -1 end; idx = idx * s[8] + v end\n"
"  return idx\n"
"end\n"
"function __sb_aget(a, i1, i2, i3, i4, i5, i6, i7, i8)\n"
"  if a == nil then __sb_fail(); return 0 end\n"
"  local idx = flat(a, i1, i2, i3, i4, i5, i6, i7, i8)\n"
"  if idx < 0 then __sb_fail(); return def(a[K_KIND]) end\n"
"  local v = a[K_DATA][idx]\n"
"  if v == nil then return def(a[K_KIND]) end\n"
"  return v\n"
"end\n"
"function __sb_aset(a, value, i1, i2, i3, i4, i5, i6, i7, i8)\n"
"  if a == nil then __sb_fail(); return nil end\n"
"  local idx = flat(a, i1, i2, i3, i4, i5, i6, i7, i8)\n"
"  if idx < 0 then __sb_fail(); return nil end\n"
"  a[K_DATA][idx] = value\n"
"  return nil\n"
"end\n"
"local data = {}\n"
"local data_count = 0\n"
"local data_cursor = 0\n"
"function __sb_data_reset()\n"
"  data = {}\n"
"  data_count = 0\n"
"  data_cursor = 0\n"
"end\n"
"function __sb_data_add_int(v)\n"
"  data_count = data_count + 1\n"
"  data[data_count] = {0, v}\n"
"end\n"
"function __sb_data_add_float(v)\n"
"  data_count = data_count + 1\n"
"  data[data_count] = {1, v}\n"
"end\n"
"function __sb_data_add_string(v)\n"
"  data_count = data_count + 1\n"
"  data[data_count] = {2, v}\n"
"end\n"
"function __sb_data_restore(index)\n"
"  if index < 0 then index = 0 end\n"
"  if index > data_count then index = data_count end\n"
"  data_cursor = index\n"
"end\n"
"local function next_data()\n"
"  data_cursor = data_cursor + 1\n"
"  local item = data[data_cursor]\n"
"  if item == nil then __sb_fail(); return nil end\n"
"  return item\n"
"end\n"
"function __sb_data_read_int()\n"
"  local item = next_data()\n"
"  if item == nil then return 0 end\n"
"  if item[1] == 1 then return __sb_ftoi(item[2]) end\n"
"  if item[1] == 2 then return __sb_stoi(item[2]) end\n"
"  return item[2]\n"
"end\n"
"function __sb_data_read_float()\n"
"  local item = next_data()\n"
"  if item == nil then return 0.0 end\n"
"  if item[1] == 0 then return __sb_itof(item[2]) end\n"
"  if item[1] == 2 then return __sb_stof(item[2]) end\n"
"  return item[2]\n"
"end\n"
"function __sb_data_read_string()\n"
"  local item = next_data()\n"
"  if item == nil then return \"\" end\n"
"  if item[1] == 2 then return item[2] end\n"
"  if item[1] == 1 then return __sb_ffmt6(item[2]) end\n"
"  return __sb_itoa(item[2])\n"
"end\n";

int lua_runtime_open(lua_State *L)
{
    const luaL_Reg *fn;

    lua_runtime_reset_failure();
    for (fn = sb_runtime_functions; fn->name != 0; fn++) {
        lua_pushcfunction(L, fn->func);
        lua_setglobal(L, fn->name);
    }
    if (luaL_loadbuffer(L, sb_runtime_prelude, sizeof(sb_runtime_prelude) - 1,
                        "=steelbasic_runtime") != 0)
        return 0;
    if (lua_pcall(L, 0, 0, 0) != 0)
        return 0;
    return 1;
}
