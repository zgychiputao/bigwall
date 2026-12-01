# BigWall 校园墙

## 启动账户服务

后端使用 C++17、CMake、SQLite3、OpenSSL 和 json-c，需要安装相应的开发库以及 pkg-config。

```sh
cmake -S backend -B backend/build
cmake --build backend/build
./backend/build/bigwall_server
```

服务监听 `127.0.0.1:8080`。默认使用 `backend/data/bigwall.db`，启动时沿用已有的 `users` 表并创建会话和管理员授权表。可通过 `BIGWALL_DB_PATH` 指定其他数据库。Vite 开发服务器会将 `/api` 请求转发给后端，前端可以直接使用相对路径。

## 账户 API

注册和登录均发送 `Content-Type: application/json`，请求体为 `{"username":"student_01","password":"your-password"}`。新用户名为 3 至 32 个英文字母、数字、下划线或连字符，区分大小写。新密码为 8 至 128 个 UTF-8 字节。

| 方法与路径 | 成功响应 |
| --- | --- |
| `POST /api/auth/register` | `201`，返回 `{"user":{"id":1,"username":"student_01","role":"user"}}` |
| `POST /api/auth/login` | `200`，返回 `user`、`token` 和以秒为单位的 `expires_in` |
| `GET /api/auth/me` | `200`，返回当前会话的 `user` |
| `POST /api/auth/logout` | `204`，撤销当前令牌 |
| `GET /api/admin/me` | `200`，返回当前管理员的 `user` |

查询账户、退出和访问管理员接口时，发送 `Authorization: Bearer <token>`。令牌有效期为 7 天。错误响应格式为 `{"error":"错误代码"}`。用户名重复返回 `409 username_taken`，账号或密码错误返回 `401 invalid_credentials`，会话缺失或失效时查询接口返回 `401 unauthenticated`，普通用户访问管理员接口返回 `403 admin_required`。

## 管理员接入

公开注册固定创建普通账户。维护者可以在数据库中为已存在的账户授权，将示例中的用户名替换为目标账户用户名。

```sql
INSERT INTO account_admins (user_id)
SELECT id FROM users WHERE username = 'student_01'
ON CONFLICT(user_id) DO NOTHING;
```

删除对应的 `account_admins` 记录即可撤销权限。后端在每次访问管理员接口时查询当前授权，因此授权变更对已有会话也生效。未来添加管理路由时，在处理器开头调用 `accounts.requireAdmin(request, response)`，返回 `false` 时直接结束请求。管理员页面可以使用 `GET /api/admin/me` 校验身份。

## 招募、个人中心与审核

以下接口均需要 `Authorization: Bearer <token>`。管理员路径另需管理员授权。内置赛事为「数学建模（国赛）」。

| 方法与路径 | 行为 |
| --- | --- |
| `GET /api/me`、`PATCH /api/me` | 查询账户资料，或提交 `nickname` 和 `bio`。 |
| `GET /api/competitions` | 查询可发布的赛事，每项含 `id` 和 `name`。 |
| `GET /api/me/posts` | 查询当前账户的全部发布记录及状态。 |
| `GET /api/posts?competition_id=1` | 浏览指定赛事审核通过的帖子。 |
| `POST /api/posts` | 提交 `competition_id`、`type`（`team` 找队伍、`member` 找队员）、`title`、`introduction`、`expectation` 和布尔值 `contact_allowed`。 |
| `PATCH /api/me/posts/{id}` | 作者修改被打回的帖子并重新送审，提交同样的招募内容字段。赛事保持原值。 |
| `POST /api/me/posts/{id}/withdraw`、`DELETE /api/me/posts/{id}` | 作者撤回或删除帖子，释放赛事并保留状态记录。 |
| `POST /api/competition-requests` | 通过 `{"name":"赛事名称"}` 提交自定义赛事申请。 |
| `GET /api/me/competition-requests`、`GET /api/me/contacts` | 查询自己的赛事申请和收到的站内联系。 |
| `POST /api/posts/{id}/contacts` | 用 `{"content":"联系内容"}` 联系一条已通过审核且开启联系的他人帖子。 |
| `GET /api/admin/posts`、`GET /api/admin/competition-requests` | 查询两类待审核记录。 |
| `PATCH /api/admin/posts/{id}`、`PATCH /api/admin/competition-requests/{id}` | 提交 `{"status":"approved"}` 或 `{"status":"rejected"}`。 |

待审核、已通过和已打回的帖子均占用赛事。同一账户重复提交同一赛事返回 `409 competition_occupied`。自定义赛事由管理员单独审核，批准后才能用于发布。

首次启动新版时自动迁移招募数据。同一账户在同一赛事有多条旧帖时，优先保留最新已通过的一条，其次保留最新一条，其余标为已撤回。未审核的旧自定义赛事会进入赛事申请队列。旧浏览器里的本地资料、招募及联系记录仍在原浏览器中，服务端资料按登录账户保存。
