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

## 招募 API

下列接口均需要 `Authorization: Bearer <token>`。内置赛事为「数学建模（国赛）」。

| 方法与路径 | 行为 |
| --- | --- |
| `GET /api/recruitment/posts` | 返回 `{"posts":[...],"competitions":[...]}`，包括所有审核通过的帖子和当前账户自己的帖子。每条记录的 `mine` 字段标记是否属于当前账户。 |
| `POST /api/recruitment/posts` | 接收 `type`（`team` 找队伍，`member` 找队员）、`competition`、`title`、`introduction`、`expectation` 和布尔值 `contactAllowed`。返回 `201`、帖子 ID 和 `pending` 状态。 |
| `DELETE /api/recruitment/posts/{id}` | 作者删除自己的帖子，成功返回 `204`。 |
| `GET /api/admin/recruitment/posts` | 管理员查询所有待审核帖子。 |
| `PATCH /api/admin/recruitment/posts/{id}` | 管理员提交 `{"status":"approved"}` 或 `{"status":"rejected"}`，成功返回 `204`。 |

自定义赛事和招募帖使用同一次提交。管理员审核时可看到同一条提交中的赛事名称和帖子内容，批准后帖子公开，自定义赛事加入赛事列表。驳回的提交不会新增赛事。

浏览器中旧的本地招募记录没有账户归属，仍保留在浏览器中。后端招募列表从新提交的记录开始。
