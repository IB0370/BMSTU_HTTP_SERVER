-- сценарий E (mixed): все 8 ручек, поровну — по 12.5% на каждую.
-- Для операций по id берём недавние id из ответов (response()), а пока их нет —
-- случайный id 1..1000 из наполнения scripts/seed.sh.
math.randomseed(os.time())
local max_id = 1000

local known = {}
local known_count = 0
local known_pos = 1
local KNOWN_MAX = 300

function response(status, headers, body)
    local id = body and body:match('"id"%s*:%s*(%d+)')
    if id then
        known[known_pos] = tonumber(id)
        known_pos = known_pos % KNOWN_MAX + 1
        if known_count < KNOWN_MAX then
            known_count = known_count + 1
        end
    end
end

request = function()
    local r = math.random()
    local id = math.random(1, max_id)
    if known_count > 0 then
        local pick = known[math.random(1, known_count)]
        if pick then
            id = pick
        end
    end
    local json = {["Content-Type"] = "application/json"}

    if r < 0.125 then
        return wrk.format("GET", "/health")
    elseif r < 0.25 then
        return wrk.format("GET", "/items?offset=0&limit=100")
    elseif r < 0.375 then
        return wrk.format("GET", "/items/" .. id)
    elseif r < 0.5 then
        return wrk.format("POST", "/items", json,
            string.format('{"name":"mixed-%d","value":%d}', id, id))
    elseif r < 0.625 then
        return wrk.format("PUT", "/items/" .. id, json,
            string.format('{"name":"mixed-%d","value":%d}', id, id))
    elseif r < 0.75 then
        return wrk.format("PATCH", "/items/" .. id, json, '{"value":1}')
    elseif r < 0.875 then
        return wrk.format("DELETE", "/items/" .. id)
    else
        return wrk.format("POST", "/items/" .. id .. "/increment", json, '{"delta":1}')
    end
end
