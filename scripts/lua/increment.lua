-- сценарий D (hot key): 100% POST /items/1/increment
wrk.method = "POST"
wrk.path = "/items/1/increment"
wrk.headers["Content-Type"] = "application/json"
wrk.body = '{"delta":1}'
