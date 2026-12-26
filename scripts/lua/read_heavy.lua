-- сценарий B (read-heavy): 90% GET /items/{id}, 10% PATCH /items/{id}
math.randomseed(os.time())
local max_id = 1000

request = function()
    local id = math.random(1, max_id)
    if math.random() < 0.9 then
        return wrk.format("GET", "/items/" .. id)
    end
    return wrk.format("PATCH", "/items/" .. id,
        {["Content-Type"] = "application/json"}, '{"value":1}')
end
