-- minicc.lua: a small optimising compiler for a toy language, written in Lua
-- and run on the unmodified Lua 5.4 interpreter. Stand-in for SPEC 403.gcc:
-- lexing, recursive-descent parsing into heap-allocated AST nodes, constant
-- folding and CSE through string-keyed hash tables, lowering to a linear IR,
-- linear-scan register allocation, assembly-text emission, and finally an IR
-- interpreter. Everything runs in Lua tables and strings, so the access
-- pattern is the interpreter's (pointer-heavy, GC-managed heap) plus the
-- compiler's own data structures.
--
-- Integer arithmetic only: the core has no FPU and newlib-nano's printf has
-- no %g, so no Lua float is ever created ("//" and "&" instead of "/").
--
-- The C driver calls, in order:
--   gen(nfuncs, nstmts)  setup (not measured): build the source text
--   parse()              phase "parse"
--   opt()                phase "opt"
--   codegen()            phase "codegen"
--   exec(fuel)           phase "exec"
--   result()             -> assembly text, exec result, stats

local M = {}

local concat = table.concat
local byte, sub, find = string.byte, string.sub, string.find
local tostring = tostring

local seed = 12345
local function rnd(n)                       -- integer in [0, n)
  seed = (seed * 1103515245 + 12345) & 0x7fffffff
  return (seed >> 8) % n
end

------------------------------------------------------------ source generator

local BINOPS = { "+", "-", "*", "&", "|", "^", "<", "==" }

local function gen_expr(depth, vars, fidx, out)
  local r = rnd(10)
  if depth <= 0 or r < 3 then
    if rnd(3) > 0 then out[#out + 1] = vars[rnd(#vars) + 1]
    else out[#out + 1] = tostring(rnd(1000)) end
  elseif r == 3 and fidx > 0 then
    -- call one of the (up to) four previous functions
    local lo = fidx - 4
    if lo < 0 then lo = 0 end
    out[#out + 1] = "f" .. (lo + rnd(fidx - lo)) .. "("
    gen_expr(depth - 1, vars, fidx, out)
    out[#out + 1] = ", "
    gen_expr(depth - 1, vars, fidx, out)
    out[#out + 1] = ")"
  elseif r == 4 then
    -- constant subexpression, food for the folder
    out[#out + 1] = "(" .. rnd(100) .. " " .. BINOPS[rnd(6) + 1] .. " " .. rnd(100) .. ")"
  else
    out[#out + 1] = "("
    gen_expr(depth - 1, vars, fidx, out)
    out[#out + 1] = " " .. BINOPS[rnd(#BINOPS) + 1] .. " "
    gen_expr(depth - 1, vars, fidx, out)
    out[#out + 1] = ")"
  end
end

local loop_id = 0

local function gen_block(depth, vars, fidx, nstmt, out, indent)
  for _ = 1, nstmt do
    local r = rnd(10)
    if r < 4 then
      local v = "v" .. #vars
      out[#out + 1] = indent .. "let " .. v .. " = "
      gen_expr(3, vars, fidx, out)
      out[#out + 1] = ";\n"
      vars[#vars + 1] = v
    elseif r < 7 or depth <= 0 then
      out[#out + 1] = indent .. vars[rnd(#vars) + 1] .. " = "
      gen_expr(3, vars, fidx, out)
      out[#out + 1] = ";\n"
    elseif r < 9 then
      out[#out + 1] = indent .. "if "
      gen_expr(2, vars, fidx, out)
      out[#out + 1] = " {\n"
      gen_block(depth - 1, vars, fidx, 1 + rnd(3), out, indent .. "  ")
      out[#out + 1] = indent .. "} else {\n"
      gen_block(depth - 1, vars, fidx, 1 + rnd(3), out, indent .. "  ")
      out[#out + 1] = indent .. "}\n"
    else
      loop_id = loop_id + 1
      local c = "i" .. loop_id
      out[#out + 1] = indent .. "let " .. c .. " = 0;\n"
      out[#out + 1] = indent .. "while " .. c .. " < " .. (2 + rnd(6)) .. " {\n"
      gen_block(depth - 1, vars, fidx, 1 + rnd(3), out, indent .. "  ")
      out[#out + 1] = indent .. "  " .. c .. " = " .. c .. " + 1;\n"
      out[#out + 1] = indent .. "}\n"
    end
  end
end

local source, nfuncs

function M.gen(nf, nstmt)
  local out = {}
  nfuncs = nf
  for f = 0, nf - 1 do
    local vars = { "a", "b" }
    out[#out + 1] = "fn f" .. f .. "(a, b) {\n"
    gen_block(2, vars, f, nstmt, out, "  ")
    out[#out + 1] = "  return "
    gen_expr(3, vars, f, out)
    out[#out + 1] = ";\n}\n"
  end
  source = concat(out)
  return #source
end

------------------------------------------------------------------ lexer

local tk_kind, tk_val, ntok    -- parallel token arrays

local PUNCT2 = { ["=="] = true }
local KEYWORDS = { fn = true, let = true, ["if"] = true, ["else"] = true,
                   ["while"] = true, ["return"] = true }

local function lex(src)
  tk_kind, tk_val, ntok = {}, {}, 0
  local pos, len = 1, #src
  while pos <= len do
    local c = byte(src, pos)
    if c == 32 or c == 10 then                       -- space, newline
      pos = pos + 1
    elseif (c >= 97 and c <= 122) or c == 95 then    -- identifier/keyword
      local s, e = find(src, "^[%a_][%w_]*", pos)
      local word = sub(src, s, e)
      ntok = ntok + 1
      if KEYWORDS[word] then tk_kind[ntok] = word; tk_val[ntok] = word
      else tk_kind[ntok] = "id"; tk_val[ntok] = word end
      pos = e + 1
    elseif c >= 48 and c <= 57 then                  -- integer literal
      local v = 0
      while c and c >= 48 and c <= 57 do
        v = v * 10 + (c - 48)
        pos = pos + 1
        c = byte(src, pos)
      end
      ntok = ntok + 1
      tk_kind[ntok] = "num"; tk_val[ntok] = v
    else                                             -- punctuation
      local two = sub(src, pos, pos + 1)
      ntok = ntok + 1
      if PUNCT2[two] then
        tk_kind[ntok] = two; pos = pos + 2
      else
        tk_kind[ntok] = sub(src, pos, pos); pos = pos + 1
      end
      tk_val[ntok] = tk_kind[ntok]
    end
  end
  ntok = ntok + 1
  tk_kind[ntok] = "eof"; tk_val[ntok] = "eof"
end

----------------------------------------------------------------- parser

local p                         -- current token index
local PREC = { ["=="] = 1, ["<"] = 2, ["|"] = 3, ["^"] = 4, ["&"] = 5,
               ["+"] = 6, ["-"] = 6, ["*"] = 7 }

local function expect(k)
  if tk_kind[p] ~= k then error("parse error: expected " .. k .. " got " .. tk_kind[p]) end
  p = p + 1
  return tk_val[p - 1]
end

local parse_expr

local function parse_primary()
  local k = tk_kind[p]
  if k == "num" then
    p = p + 1
    return { k = "num", v = tk_val[p - 1] }
  elseif k == "id" then
    local name = tk_val[p]
    p = p + 1
    if tk_kind[p] == "(" then
      p = p + 1
      local args = { parse_expr(0) }
      while tk_kind[p] == "," do p = p + 1; args[#args + 1] = parse_expr(0) end
      expect(")")
      return { k = "call", f = name, args = args }
    end
    return { k = "var", name = name }
  elseif k == "(" then
    p = p + 1
    local e = parse_expr(0)
    expect(")")
    return e
  end
  error("parse error at token " .. p .. ": " .. k)
end

parse_expr = function(minprec)
  local lhs = parse_primary()
  while true do
    local op = tk_kind[p]
    local prec = PREC[op]
    if not prec or prec <= minprec then return lhs end
    p = p + 1
    lhs = { k = "bin", op = op, a = lhs, b = parse_expr(prec) }
  end
end

local parse_block

local function parse_stmt()
  local k = tk_kind[p]
  if k == "let" then
    p = p + 1
    local name = expect("id")
    expect("=")
    local e = parse_expr(0)
    expect(";")
    return { k = "set", name = name, e = e }
  elseif k == "if" then
    p = p + 1
    local c = parse_expr(0)
    local t = parse_block()
    expect("else")
    return { k = "if", c = c, t = t, f = parse_block() }
  elseif k == "while" then
    p = p + 1
    local c = parse_expr(0)
    return { k = "while", c = c, body = parse_block() }
  elseif k == "return" then
    p = p + 1
    local e = parse_expr(0)
    expect(";")
    return { k = "ret", e = e }
  else
    local name = expect("id")
    expect("=")
    local e = parse_expr(0)
    expect(";")
    return { k = "set", name = name, e = e }
  end
end

parse_block = function()
  expect("{")
  local body = {}
  while tk_kind[p] ~= "}" do body[#body + 1] = parse_stmt() end
  p = p + 1
  return body
end

local funcs                     -- array of { name, params, body }
local func_index                -- name -> index

function M.parse()
  lex(source)
  p = 1
  funcs, func_index = {}, {}
  while tk_kind[p] == "fn" do
    p = p + 1
    local name = expect("id")
    expect("(")
    local params = { expect("id") }
    while tk_kind[p] == "," do p = p + 1; params[#params + 1] = expect("id") end
    expect(")")
    local f = { name = name, params = params, body = parse_block() }
    funcs[#funcs + 1] = f
    func_index[name] = #funcs
  end
  expect("eof")
  return ntok
end

-------------------------------------------------------------- optimiser

local function wrap(x) return x & 0xffffffff end   -- 32-bit target words

local FOLD = {
  ["+"] = function(a, b) return wrap(a + b) end,
  ["-"] = function(a, b) return wrap(a - b) end,
  ["*"] = function(a, b) return wrap(a * b) end,
  ["&"] = function(a, b) return a & b end,
  ["|"] = function(a, b) return a | b end,
  ["^"] = function(a, b) return a ~ b end,
  ["<"] = function(a, b) return a < b and 1 or 0 end,
  ["=="] = function(a, b) return a == b and 1 or 0 end,
}

local nfolded, ncse

-- Returns the simplified node and its structural key (for CSE).
local function opt_expr(e, cse)
  local k = e.k
  if k == "num" then return e, "#" .. e.v end
  if k == "var" then return e, "$" .. e.name end
  if k == "call" then
    local keys = {}
    for i = 1, #e.args do e.args[i], keys[i] = opt_expr(e.args[i], cse) end
    return e, nil                 -- calls are never CSE'd
  end
  local a, ka = opt_expr(e.a, cse)
  local b, kb = opt_expr(e.b, cse)
  e.a, e.b = a, b
  local op = e.op
  if a.k == "num" and b.k == "num" then
    nfolded = nfolded + 1
    local v = FOLD[op](a.v, b.v)
    return { k = "num", v = v }, "#" .. v
  end
  -- algebraic identities
  if b.k == "num" then
    local v = b.v
    if v == 0 and (op == "+" or op == "-" or op == "|" or op == "^") then nfolded = nfolded + 1; return a, ka end
    if v == 1 and op == "*" then nfolded = nfolded + 1; return a, ka end
    if v == 0 and (op == "*" or op == "&") then nfolded = nfolded + 1; return b, kb end
  end
  if a.k == "num" and a.v == 0 and (op == "+" or op == "|" or op == "^") then
    nfolded = nfolded + 1; return b, kb
  end
  if ka and kb then
    local key = op .. "(" .. ka .. "," .. kb .. ")"
    local prev = cse[key]
    if prev then ncse = ncse + 1; return prev, key end
    cse[key] = e
    return e, key
  end
  return e, nil
end

local opt_block

-- Any assignment invalidates CSE entries; keep it simple and conservative:
-- the CSE table is reset at every statement that writes a variable.
local function opt_stmt(s, cse, out)
  local k = s.k
  if k == "set" then
    s.e = opt_expr(s.e, cse)
    out[#out + 1] = s
    return {}
  elseif k == "ret" then
    s.e = opt_expr(s.e, cse)
    out[#out + 1] = s
    return cse
  elseif k == "if" then
    s.c = opt_expr(s.c, cse)
    if s.c.k == "num" then          -- dead branch elimination
      nfolded = nfolded + 1
      local live = (s.c.v ~= 0) and s.t or s.f
      return opt_block(live, {}, out)
    end
    local t, f = {}, {}
    opt_block(s.t, {}, t); opt_block(s.f, {}, f)
    s.t, s.f = t, f
    out[#out + 1] = s
    return {}
  else -- while
    s.c = opt_expr(s.c, {})
    local body = {}
    opt_block(s.body, {}, body)
    s.body = body
    out[#out + 1] = s
    return {}
  end
end

opt_block = function(stmts, cse, out)
  for i = 1, #stmts do
    cse = opt_stmt(stmts[i], cse, out)
    if stmts[i].k == "ret" then break end
  end
  return cse
end

function M.opt()
  nfolded, ncse = 0, 0
  for i = 1, #funcs do
    local out = {}
    opt_block(funcs[i].body, {}, out)
    funcs[i].body = out
  end
  return nfolded + ncse
end

---------------------------------------------------------- lowering to IR

-- IR instruction: { op, dst, a, b } with virtual registers; variables live
-- in numbered frame slots. Ops: li, ld, st, bin(op), call, jz, jmp, lab, ret.
local ir_funcs
local cur, nvreg, nlabel, slots, nslots

local function emit(op, dst, a, b, x)
  cur[#cur + 1] = { op = op, dst = dst, a = a, b = b, x = x }
end

local function slot_of(name)
  local s = slots[name]
  if not s then nslots = nslots + 1; s = nslots; slots[name] = s end
  return s
end

local function newreg() nvreg = nvreg + 1; return nvreg end
local function newlabel() nlabel = nlabel + 1; return nlabel end

local function lower_expr(e)
  local k = e.k
  if k == "num" then
    local r = newreg(); emit("li", r, e.v); return r
  elseif k == "var" then
    local r = newreg(); emit("ld", r, slot_of(e.name)); return r
  elseif k == "call" then
    local args = {}
    for i = 1, #e.args do args[i] = lower_expr(e.args[i]) end
    local r = newreg(); emit("call", r, func_index[e.f], nil, args); return r
  end
  local a = lower_expr(e.a)
  local b = lower_expr(e.b)
  local r = newreg(); emit(e.op, r, a, b); return r
end

local function lower_block(stmts)
  for i = 1, #stmts do
    local s = stmts[i]
    local k = s.k
    if k == "set" then
      emit("st", nil, slot_of(s.name), lower_expr(s.e))
    elseif k == "ret" then
      emit("ret", nil, lower_expr(s.e))
    elseif k == "if" then
      local lelse, lend = newlabel(), newlabel()
      emit("jz", nil, lower_expr(s.c), lelse)
      lower_block(s.t)
      emit("jmp", nil, lend)
      emit("lab", nil, lelse)
      lower_block(s.f)
      emit("lab", nil, lend)
    else
      local ltop, lend = newlabel(), newlabel()
      emit("lab", nil, ltop)
      emit("jz", nil, lower_expr(s.c), lend)
      lower_block(s.body)
      emit("jmp", nil, ltop)
      emit("lab", nil, lend)
    end
  end
end

-- Linear-scan allocation of virtual registers onto NPHYS physical
-- registers; the rest spill to stack slots.
local NPHYS = 6

-- Which register operands an instruction reads.
local USES_A = { ret = true, jz = true }
local NO_USES = { li = true, ld = true, jmp = true, lab = true }

local function regalloc(code)
  local last = {}               -- vreg -> index of its last definition/use
  for i = 1, #code do
    local ins = code[i]
    local op = ins.op
    if ins.dst then last[ins.dst] = i end
    if op == "st" then
      last[ins.b] = i
    elseif op == "call" then
      for j = 1, #ins.x do last[ins.x[j]] = i end
    elseif USES_A[op] then
      last[ins.a] = i
    elseif not NO_USES[op] then  -- binary operator
      last[ins.a] = i
      last[ins.b] = i
    end
  end
  local loc, free, active, nspill = {}, {}, {}, 0
  for r = NPHYS, 1, -1 do free[#free + 1] = r end
  for i = 1, #code do
    -- expire intervals that ended before this instruction
    local j = 1
    while j <= #active do
      local v = active[j]
      if last[v] < i then
        free[#free + 1] = loc[v]
        active[j] = active[#active]
        active[#active] = nil
      else
        j = j + 1
      end
    end
    local d = code[i].dst
    if d then
      if #free > 0 then
        loc[d] = free[#free]; free[#free] = nil
        active[#active + 1] = d
      else
        nspill = nspill + 1
        loc[d] = -nspill
      end
    end
  end
  return loc, nspill
end

local asm_parts, total_spills

local function rname(loc, v)
  local l = loc[v]
  if l > 0 then return "r" .. l end
  return "[sp+" .. (-l * 4) .. "]"
end

local function emit_asm(f, code, loc, nspill)
  local out = asm_parts
  out[#out + 1] = f.name .. ":\n  enter " .. (nslots + nspill) * 4 .. "\n"
  for i = 1, #code do
    local ins = code[i]
    local op = ins.op
    if op == "li" then
      out[#out + 1] = "  li " .. rname(loc, ins.dst) .. ", " .. ins.a .. "\n"
    elseif op == "ld" then
      out[#out + 1] = "  lw " .. rname(loc, ins.dst) .. ", " .. ins.a * 4 .. "(fp)\n"
    elseif op == "st" then
      out[#out + 1] = "  sw " .. rname(loc, ins.b) .. ", " .. ins.a * 4 .. "(fp)\n"
    elseif op == "ret" then
      out[#out + 1] = "  mv a0, " .. rname(loc, ins.a) .. "\n  leave\n"
    elseif op == "jz" then
      out[#out + 1] = "  beqz " .. rname(loc, ins.a) .. ", .L" .. ins.b .. "\n"
    elseif op == "jmp" then
      out[#out + 1] = "  j .L" .. ins.a .. "\n"
    elseif op == "lab" then
      out[#out + 1] = ".L" .. ins.a .. ":\n"
    elseif op == "call" then
      local args = {}
      for j = 1, #ins.x do args[j] = rname(loc, ins.x[j]) end
      out[#out + 1] = "  call f" .. (ins.a - 1) .. "(" .. concat(args, ", ") .. ") -> "
                      .. rname(loc, ins.dst) .. "\n"
    else
      out[#out + 1] = "  " .. op .. " " .. rname(loc, ins.dst) .. ", "
                      .. rname(loc, ins.a) .. ", " .. rname(loc, ins.b) .. "\n"
    end
  end
end

function M.codegen()
  ir_funcs, asm_parts, total_spills = {}, {}, 0
  nlabel = 0
  for i = 1, #funcs do
    local f = funcs[i]
    cur, nvreg, slots, nslots = {}, 0, {}, 0
    for j = 1, #f.params do slot_of(f.params[j]) end
    lower_block(f.body)
    local zero = newreg()           -- implicit "return 0" at the end
    emit("li", zero, 0)
    emit("ret", nil, zero)
    local loc, nspill = regalloc(cur)
    total_spills = total_spills + nspill
    emit_asm(f, cur, loc, nspill)
    -- resolve labels to instruction indices for the interpreter
    local labels = {}
    for k = 1, #cur do if cur[k].op == "lab" then labels[cur[k].a] = k end end
    ir_funcs[i] = { code = cur, nregs = nvreg, nslots = nslots, labels = labels }
  end
  return #asm_parts
end

------------------------------------------------------------ interpreter

local fuel

local function run(fi, a, b)
  local f = ir_funcs[fi]
  local code, labels = f.code, f.labels
  local reg, slot = {}, {}
  for s = 1, f.nslots do slot[s] = 0 end
  slot[1], slot[2] = a, b
  local pc = 1
  while true do
    if fuel <= 0 then return 0 end
    fuel = fuel - 1
    local ins = code[pc]
    local op = ins.op
    pc = pc + 1
    if op == "li" then reg[ins.dst] = ins.a
    elseif op == "ld" then reg[ins.dst] = slot[ins.a]
    elseif op == "st" then slot[ins.a] = reg[ins.b]
    elseif op == "jz" then if reg[ins.a] == 0 then pc = labels[ins.b] end
    elseif op == "jmp" then pc = labels[ins.a]
    elseif op == "lab" then -- nothing
    elseif op == "ret" then return reg[ins.a]
    elseif op == "call" then
      reg[ins.dst] = run(ins.a, reg[ins.x[1]], reg[ins.x[2]])
    else
      reg[ins.dst] = FOLD[op](reg[ins.a], reg[ins.b])
    end
  end
end

local exec_result

function M.exec(f)
  local acc = 0
  for i = 1, #ir_funcs do
    fuel = f
    acc = wrap(acc * 31 + run(i, i, 7 * i))
  end
  exec_result = acc
  return acc
end

function M.result()
  return concat(asm_parts), exec_result, ntok, nfolded, ncse, total_spills
end

return M
